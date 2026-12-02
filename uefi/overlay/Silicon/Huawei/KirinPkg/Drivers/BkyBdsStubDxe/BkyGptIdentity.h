/* Public release: replace synthetic identity values with target configuration. */
// SPDX-License-Identifier: BSD-2-Clause-Patent
// Accept valid GPT changes confined to the original userdata arena.
STATIC UINT32 BkyGptU32(CONST UINT8 *P)
{
 return (UINT32)P[0]|((UINT32)P[1]<<8)|((UINT32)P[2]<<16)|((UINT32)P[3]<<24);
}
STATIC UINT64 BkyGptU64(CONST UINT8 *P)
{
 return BkyGptU32(P)|((UINT64)BkyGptU32(P+4)<<32);
}
STATIC BOOLEAN BkyGptNonzeroGuid(CONST UINT8 *P)
{
 UINTN I;UINT8 Value=0;
 for(I=0;I<16;I++) { Value|=P[I]; }
 return Value!=0;
}
STATIC UINT32 BkyGptCrc(CONST UINT8 *P,UINTN Size,BOOLEAN Header)
{
 UINT32 Crc=0xFFFFFFFF;UINTN I,Bit;
 for(I=0;I<Size;I++) {
   Crc^=(Header && I>=16 && I<20)?0:P[I];
   for(Bit=0;Bit<8;Bit++) { Crc=(Crc>>1)^((0U-(Crc&1U))&0xEDB88320U); }
 }
 return ~Crc;
}
STATIC BOOLEAN BkyValidateDiskGpt(CONST UINT8 *Header,CONST UINT8 *Entries)
{
 STATIC CONST UINT8 DiskGuid[16]={0x59,0x82,0x85,0x40,0x22,0xbe,0xb8,0x59,0xa3,0xa0,0x17,0x02,0xae,0xfa,0x23,0x47};
 UINTN I,J,Used=0;
 if(BkyGptU64(Header)!=0x5452415020494645ULL || BkyGptU32(Header+8)!=0x00010000 ||
    BkyGptU32(Header+12)!=92 || BkyGptU32(Header+20)!=0 ||
    BkyGptU64(Header+24)!=1 || BkyGptU64(Header+32)!=125014015 ||
    BkyGptU64(Header+40)!=34 ||
    BkyGptU64(Header+72)!=2 || BkyGptU32(Header+80)!=128 || BkyGptU32(Header+84)!=128) { return FALSE; }
 for(I=0;I<16;I++) { if(Header[56+I]!=DiskGuid[I]) { return FALSE; } }
 // The factory header declares LastUsable==LastPhysical. Retain that exact
 // known header for rollback; new layouts must reserve the backup GPT.
 if(BkyGptU64(Header+48)<125013981 || BkyGptU64(Header+48)>125014010) {
   if(BkyGptU64(Header+48)!=125014015 || BkyGptCrc(Header,4096,FALSE)!=0x5055424c) { return FALSE; }
 }
 if(BkyGptCrc(Header,92,TRUE)!=BkyGptU32(Header+16) ||
    BkyGptCrc(Entries,16384,FALSE)!=BkyGptU32(Header+88) ||
    BkyGptCrc(Entries,86*128,FALSE)!=0x5055424c) { return FALSE; }
 // The exact factory userdata entry also extends through LastPhysical.
 if(BkyGptU64(Header+48)==125014015) {
   return BkyGptU32(Header+88)==0x5055424c;
 }
 for(I=86;I<128;I++) {
   CONST UINT8 *Entry=Entries+I*128;
   UINT64 First,Last;
   if(!BkyGptNonzeroGuid(Entry)) { continue; }
   First=BkyGptU64(Entry+32);Last=BkyGptU64(Entry+40);
   if(First<3225088 || First>Last || Last>125013981 || !BkyGptNonzeroGuid(Entry+16)) { return FALSE; }
   for(J=86;J<I;J++) {
     CONST UINT8 *Other=Entries+J*128;
     if(BkyGptNonzeroGuid(Other) && First<=BkyGptU64(Other+40) && BkyGptU64(Other+32)<=Last) { return FALSE; }
   }
   Used++;
 }
 return Used!=0;
}
