// MS-PL. Byte-bounded parser for an OS-supplied translated CM_RESOURCE_LIST.
// Caller supplies the corresponding PDO translated-resource byte length.
inline bool BkyResourcesCoverFramebuffer(const CM_RESOURCE_LIST* list, SIZE_T bytes)
{
    if (!list || bytes < FIELD_OFFSET(CM_RESOURCE_LIST, List) || bytes > 65536) return false;
    if (reinterpret_cast<SIZE_T>(list) > static_cast<SIZE_T>(-1) - bytes) return false;
    const BYTE* base = reinterpret_cast<const BYTE*>(list);
    SIZE_T offset = FIELD_OFFSET(CM_RESOURCE_LIST, List);
    const ULONG count = list->Count;
    if (!count || count > 16) return false;
    bool covered = false;
    const ULONGLONG first = 0x34380000ULL, span = 20608000ULL;
    const ULONGLONG limit = first + span; // 0x35727400, checked constants
    for (ULONG i = 0; i < count; ++i)
    {
        const SIZE_T header = FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors);
        if (offset > bytes || header > bytes - offset) return false;
        const CM_FULL_RESOURCE_DESCRIPTOR* full =
            reinterpret_cast<const CM_FULL_RESOURCE_DESCRIPTOR*>(base + offset);
        ULONG descriptors = full->PartialResourceList.Count;
        if (descriptors > 256 || descriptors > (bytes - offset - header) / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR))
            return false;
        SIZE_T next = offset + header + static_cast<SIZE_T>(descriptors) * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
        for (ULONG j = 0; j < descriptors; ++j)
        {
            const CM_PARTIAL_RESOURCE_DESCRIPTOR& d = full->PartialResourceList.PartialDescriptors[j];
            if (d.Type == CmResourceTypeMemory)
            {
                if (d.u.Memory.Start.QuadPart < 0) return false;
                const ULONGLONG start = static_cast<ULONGLONG>(d.u.Memory.Start.QuadPart);
                const ULONGLONG length = d.u.Memory.Length;
                if (!length || start > (~0ULL) - length) return false;
                if (start <= first && start + length >= limit) covered = true;
            }
            if (d.Type == CmResourceTypeDeviceSpecific)
            {
                // Per CM layout this payload may occur only after the last descriptor.
                if (j + 1 != descriptors || d.u.DeviceSpecificData.DataSize > bytes - next) return false;
                next += d.u.DeviceSpecificData.DataSize;
            }
        }
        offset = next;
    }
    return covered; // never accept a partial/overflowed or truncated descriptor
}

// Production first-test contract: trusted OS CM list, exactly one full list
// and one memory descriptor. sizeof is the fixed structure read, NOT an
// externally supplied allocation length or a total-length API.
inline bool BkySingleTranslatedFramebuffer(const CM_RESOURCE_LIST* list)
{
    if (!list || reinterpret_cast<SIZE_T>(list) > static_cast<SIZE_T>(-1) - sizeof(CM_RESOURCE_LIST))
        return false;
    if (list->Count != 1 || list->List[0].PartialResourceList.Count != 1 ||
        list->List[0].PartialResourceList.PartialDescriptors[0].Type != CmResourceTypeMemory)
        return false;
    return BkyResourcesCoverFramebuffer(list, sizeof(CM_RESOURCE_LIST));
}
