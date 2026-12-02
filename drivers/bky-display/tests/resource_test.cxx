// MS-PL. Exercise the actual bounded parser with synthetic CM-layout records.
#include <cstddef>
#include <cstdint>
#include <cassert>
#include <cstring>
#include <iostream>
using BYTE=uint8_t; using ULONG=uint32_t; using SIZE_T=size_t; using ULONGLONG=uint64_t;
#define FIELD_OFFSET(t,f) offsetof(t,f)
constexpr BYTE CmResourceTypeMemory=3, CmResourceTypeDeviceSpecific=5;
struct PA { int64_t QuadPart; };
struct CM_PARTIAL_RESOURCE_DESCRIPTOR {
    BYTE Type,ShareDisposition; uint16_t Flags;
    union { struct { PA Start; ULONG Length; } Memory;
            struct { ULONG DataSize,Reserved1,Reserved2; } DeviceSpecificData; } u;
};
struct CM_PARTIAL_RESOURCE_LIST { uint16_t Version,Revision; ULONG Count; CM_PARTIAL_RESOURCE_DESCRIPTOR PartialDescriptors[1]; };
struct CM_FULL_RESOURCE_DESCRIPTOR { ULONG InterfaceType,BusNumber; CM_PARTIAL_RESOURCE_LIST PartialResourceList; };
struct CM_RESOURCE_LIST { ULONG Count; CM_FULL_RESOURCE_DESCRIPTOR List[1]; };
#include "../KMDOD/bky_resources.hxx"
int main() {
    CM_RESOURCE_LIST r={};r.Count=1;r.List[0].PartialResourceList.Count=1;
    auto& d=r.List[0].PartialResourceList.PartialDescriptors[0];d.Type=3;
    d.u.Memory.Start.QuadPart=0x34380000;d.u.Memory.Length=20608000;
    assert(BkyResourcesCoverFramebuffer(&r,sizeof r));
    assert(BkySingleTranslatedFramebuffer(&r));
    assert(!BkyResourcesCoverFramebuffer(nullptr,sizeof r));
    assert(!BkyResourcesCoverFramebuffer(&r,0));
    const size_t exact=offsetof(CM_RESOURCE_LIST,List)+offsetof(CM_FULL_RESOURCE_DESCRIPTOR,PartialResourceList.PartialDescriptors)+sizeof d;
    assert(BkyResourcesCoverFramebuffer(&r,exact));
    assert(!BkyResourcesCoverFramebuffer(&r,exact-1));
    --d.u.Memory.Length;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    d.u.Memory.Length=20608000;++d.u.Memory.Start.QuadPart;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    d.u.Memory.Start.QuadPart=0x3437f000;d.u.Memory.Length=20608000+4096;
    assert(BkyResourcesCoverFramebuffer(&r,sizeof r));
    d.u.Memory.Start.QuadPart=-1;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    d.u.Memory.Start.QuadPart=0x34380000;d.u.Memory.Length=0;
    assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    d.Type=5;d.u.DeviceSpecificData.DataSize=0xffffffff;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    r.List[0].PartialResourceList.Count=0xffffffff;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    r.Count=0xffffffff;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    r.Count=2;assert(!BkySingleTranslatedFramebuffer(&r));
    r.Count=1;r.List[0].PartialResourceList.Count=2;
    assert(!BkySingleTranslatedFramebuffer(&r));
    r.List[0].PartialResourceList.Count=1;d.Type=5;
    assert(!BkySingleTranslatedFramebuffer(&r));
    r.Count=0;assert(!BkyResourcesCoverFramebuffer(&r,sizeof r));
    std::cout<<"PASS resource coverage/exact-size/truncation/missing/negative/oversized-count/payload bounds\n";
}
