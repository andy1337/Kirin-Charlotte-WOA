/* SPDX-License-Identifier: GPL-2.0-only */
#include "adapter-auth-cng.h"

static const UCHAR FactoryElfSha[32]={
    0x38,0xf3,0xef,0x73,0x53,0xe3,0x39,0x77,0x0c,0x17,0x5b,0x9d,0xcb,0xd9,0xec,0xf1,
    0x2f,0x93,0x7b,0x15,0x0c,0x0e,0xd3,0xce,0xd4,0x01,0xa1,0x18,0xb6,0xfa,0x7d,0x8b};
static const UCHAR FactoryDataSha[32]={
    0x61,0xea,0x6b,0x07,0x53,0x3b,0x64,0xaf,0x10,0x55,0xc0,0x1c,0xac,0x89,0xc6,0x14,
    0x15,0x42,0xf9,0xfe,0xc8,0xb4,0x5c,0xc6,0x1a,0xd6,0x75,0x83,0x74,0x18,0x3f,0x08};

static int Key(void *context,unsigned index,uint8_t out[32])
{
    BKY_ADAPTER_AUTH_CNG *a=context;
    if(!a || !a->Ready || !a->Algorithm || (index!=2 && index!=3))return 0;
    RtlCopyMemory(out,a->Keys[index-2],32);return 1;
}
static int Sha(void *context,const uint8_t *input,size_t bytes,uint8_t out[32])
{
    BKY_ADAPTER_AUTH_CNG *a=context;
    if(!a || !a->Ready || !a->Algorithm || bytes!=48 || KeGetCurrentIrql()!=PASSIVE_LEVEL)return 0;
    return NT_SUCCESS(BCryptHash(a->Algorithm,NULL,0,(PUCHAR)input,(ULONG)bytes,out,32));
}

VOID BkyAdapterAuthUninitialize(BKY_ADAPTER_AUTH_CNG *a)
{
    if(!a || KeGetCurrentIrql()!=PASSIVE_LEVEL)return;
    a->Ready=FALSE;
    RtlSecureZeroMemory(a->Keys,sizeof(a->Keys));
    if(a->Algorithm)BCryptCloseAlgorithmProvider(a->Algorithm,0);
    a->Algorithm=NULL;
}

NTSTATUS BkyAdapterAuthInitialize(BKY_ADAPTER_AUTH_CNG *a)
{
    UCHAR material[176]={0},digest[32]={0},nonzero[2]={0};
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;IO_STATUS_BLOCK ios={0};HANDLE file=NULL;
    FILE_STANDARD_INFORMATION standard={0};FILE_ATTRIBUTE_TAG_INFORMATION tag={0};
    LARGE_INTEGER offset={0};NTSTATUS status;
    if(!a || KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    if(a->Algorithm || a->Ready)return STATUS_INVALID_DEVICE_STATE;
    RtlSecureZeroMemory(a->Keys,sizeof(a->Keys));
    status=BCryptOpenAlgorithmProvider(&a->Algorithm,BCRYPT_SHA256_ALGORITHM,NULL,0);
    if(!NT_SUCCESS(status))goto done;
    RtlInitUnicodeString(&name,L"\\SystemRoot\\System32\\drivers\\BkyChargerAuth.bin");
    InitializeObjectAttributes(&attributes,&name,OBJ_KERNEL_HANDLE|OBJ_CASE_INSENSITIVE,NULL,NULL);
    status=ZwCreateFile(&file,GENERIC_READ|SYNCHRONIZE,&attributes,&ios,NULL,
        FILE_ATTRIBUTE_NORMAL,FILE_SHARE_READ,FILE_OPEN,
        FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT|FILE_OPEN_REPARSE_POINT,NULL,0);
    if(!NT_SUCCESS(status))goto done;
    status=ZwQueryInformationFile(file,&ios,&standard,sizeof(standard),FileStandardInformation);
    if(!NT_SUCCESS(status))goto done;
    if(standard.Directory || standard.EndOfFile.QuadPart!=sizeof(material)) {
        status=STATUS_FILE_CORRUPT_ERROR;goto done;
    }
    status=ZwQueryInformationFile(file,&ios,&tag,sizeof(tag),FileAttributeTagInformation);
    if(!NT_SUCCESS(status))goto done;
    if(tag.FileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) {status=STATUS_FILE_CORRUPT_ERROR;goto done;}
    status=ZwReadFile(file,NULL,NULL,NULL,&ios,material,sizeof(material),&offset,NULL);
    if(!NT_SUCCESS(status))goto done;
    if(ios.Information!=sizeof(material) ||
        RtlCompareMemory(material,"BKYAUT01",8)!=8 ||
        material[8]!=1 || material[9] || material[10] || material[11] ||
        material[12]!=176 || material[13] || material[14] || material[15] ||
        RtlCompareMemory(material+16,FactoryElfSha,32)!=32 ||
        RtlCompareMemory(material+48,FactoryDataSha,32)!=32) {
        status=STATUS_FILE_CORRUPT_ERROR;goto done;
    }
    status=BCryptHash(a->Algorithm,NULL,0,material,144,digest,sizeof(digest));
    if(!NT_SUCCESS(status))goto done;
    if(RtlCompareMemory(digest,material+144,32)!=32 ||
        RtlCompareMemory(material+80,material+112,32)==32) {
        status=STATUS_FILE_CORRUPT_ERROR;goto done;
    }
    for(ULONG i=0;i<32;i++) {nonzero[0]|=material[80+i];nonzero[1]|=material[112+i];}
    if(!nonzero[0] || !nonzero[1]) {status=STATUS_FILE_CORRUPT_ERROR;goto done;}
    RtlCopyMemory(a->Keys,material+80,sizeof(a->Keys));a->Ready=TRUE;
done:
    if(file)ZwClose(file);
    RtlSecureZeroMemory(material,sizeof(material));RtlSecureZeroMemory(digest,sizeof(digest));
    if(!NT_SUCCESS(status))BkyAdapterAuthUninitialize(a);
    return status;
}

int BkyAdapterAuthVerify(void *context,const uint8_t *transcript,size_t bytes)
{
    BKY_ADAPTER_AUTH_CNG *a=context;
    if(!a || !a->Ready || KeGetCurrentIrql()!=PASSIVE_LEVEL)return 0;
    struct bky_adapter_auth_io io={a,Key,Sha};
    return bky_adapter_auth_callback(&io,transcript,bytes);
}

int BkyAdapterAuthRandom(void *context,uint8_t *out,size_t bytes)
{
    BKY_ADAPTER_AUTH_CNG *a=context;
    if(!a || !a->Ready || !out || bytes!=8 || KeGetCurrentIrql()!=PASSIVE_LEVEL)return 0;
    return NT_SUCCESS(BCryptGenRandom(NULL,out,(ULONG)bytes,BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}
