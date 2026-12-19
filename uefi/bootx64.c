
#include <stdint.h>
#include <stddef.h>

#define EFIAPI __attribute__((ms_abi))
#define UNUSED __attribute__((unused))

typedef uint64_t UINTN;
typedef int64_t  INTN;
typedef uint64_t EFI_STATUS;
typedef uint64_t EFI_PHYSICAL_ADDRESS;
typedef uint64_t EFI_VIRTUAL_ADDRESS;
typedef void    *EFI_HANDLE;
typedef uint16_t CHAR16;
typedef uint8_t  BOOLEAN;

#define EFI_SUCCESS 0ULL
#define EFI_ERROR_BIT (1ULL << 63)
#define EFI_ERROR(s) ((s) & EFI_ERROR_BIT)

#define EFI_FILE_MODE_READ 1ULL
#define EFI_LOCATE_SEARCH_HANDLES 0


#define EfiReservedMemoryType      0
#define EfiLoaderCode              1
#define EfiLoaderData              2
#define EfiBootServicesCode        3
#define EfiBootServicesData        4
#define EfiRuntimeServicesCode     5
#define EfiRuntimeServicesData     6
#define EfiConventionalMemory      7
#define EfiUnusableMemory          8
#define EfiACPIReclaimMemory       9
#define EfiACPIMemoryNVS           10
#define EfiMemoryMappedIO          11
#define EfiMemoryMappedIOPortSpace 12
#define EfiPalCode                 13
#define EfiPersistentMemory        14

typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
} EFI_GUID;

typedef struct {
    uint64_t Signature;
    uint32_t Revision;
    uint32_t HeaderSize;
    uint32_t CRC32;
    uint32_t Reserved;
} EFI_TABLE_HEADER;


typedef struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_TEXT_STRING)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *, CHAR16 *);
typedef EFI_STATUS (EFIAPI *EFI_TEXT_CLEAR_SCREEN)(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *);
struct _EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL {
    void *Reset;
    EFI_TEXT_STRING OutputString;
    void *TestString;
    void *QueryMode;
    void *SetMode;
    void *SetAttribute;
    EFI_TEXT_CLEAR_SCREEN ClearScreen;
    void *SetCursorPosition;
    void *EnableCursor;
    void *Mode;
};


typedef struct {
    uint8_t Blue;
    uint8_t Green;
    uint8_t Red;
    uint8_t Reserved;
} EFI_GRAPHICS_OUTPUT_BLT_PIXEL;

typedef struct {
    uint32_t RedMask;
    uint32_t GreenMask;
    uint32_t BlueMask;
    uint32_t ReservedMask;
} EFI_PIXEL_BITMASK;

typedef struct {
    uint32_t Version;
    uint32_t HorizontalResolution;
    uint32_t VerticalResolution;
    uint32_t PixelFormat;
    EFI_PIXEL_BITMASK PixelInformation;
    uint32_t PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

typedef struct {
    uint32_t MaxMode;
    uint32_t Mode;
    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *Info;
    UINTN SizeOfInfo;
    EFI_PHYSICAL_ADDRESS FrameBufferBase;
    UINTN FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct _EFI_GRAPHICS_OUTPUT_PROTOCOL EFI_GRAPHICS_OUTPUT_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_GOP_QUERY_MODE)(EFI_GRAPHICS_OUTPUT_PROTOCOL *, uint32_t, UINTN *, EFI_GRAPHICS_OUTPUT_MODE_INFORMATION **);
typedef EFI_STATUS (EFIAPI *EFI_GOP_SET_MODE)(EFI_GRAPHICS_OUTPUT_PROTOCOL *, uint32_t);
struct _EFI_GRAPHICS_OUTPUT_PROTOCOL {
    EFI_GOP_QUERY_MODE QueryMode;
    EFI_GOP_SET_MODE SetMode;
    void *Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
};


typedef struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;
typedef struct _EFI_FILE_PROTOCOL EFI_FILE_PROTOCOL;
typedef EFI_STATUS (EFIAPI *EFI_SFS_OPEN_VOLUME)(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *, EFI_FILE_PROTOCOL **);
struct _EFI_SIMPLE_FILE_SYSTEM_PROTOCOL {
    uint64_t Revision;
    EFI_SFS_OPEN_VOLUME OpenVolume;
};

typedef EFI_STATUS (EFIAPI *EFI_FILE_OPEN)(EFI_FILE_PROTOCOL *, EFI_FILE_PROTOCOL **, CHAR16 *, uint64_t, uint64_t);
typedef EFI_STATUS (EFIAPI *EFI_FILE_CLOSE)(EFI_FILE_PROTOCOL *);
typedef EFI_STATUS (EFIAPI *EFI_FILE_READ)(EFI_FILE_PROTOCOL *, UINTN *, void *);
struct _EFI_FILE_PROTOCOL {
    uint64_t Revision;
    EFI_FILE_OPEN Open;
    EFI_FILE_CLOSE Close;
    void *Delete;
    EFI_FILE_READ Read;
    void *Write;
    void *GetPosition;
    void *SetPosition;
    void *GetInfo;
    void *SetInfo;
    void *Flush;
};


typedef struct {
    uint32_t Revision;
    EFI_HANDLE ParentHandle;
    void *SystemTable;
    EFI_HANDLE DeviceHandle;
    void *FilePath;
    void *Reserved;
    uint32_t LoadOptionsSize;
    void *LoadOptions;
    void *ImageBase;
    uint64_t ImageSize;
    uint32_t ImageCodeType;
    uint32_t ImageDataType;
    void *Unload;
} EFI_LOADED_IMAGE_PROTOCOL;


typedef struct {
    uint32_t Type;
    uint32_t Pad;
    uint64_t PhysicalStart;
    uint64_t VirtualStart;
    uint64_t NumberOfPages;
    uint64_t Attribute;
} EFI_MEMORY_DESCRIPTOR;


typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL;
    void *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(uint32_t, uint32_t, UINTN, EFI_PHYSICAL_ADDRESS *);
    EFI_STATUS (EFIAPI *FreePages)(EFI_PHYSICAL_ADDRESS, UINTN);
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *, EFI_MEMORY_DESCRIPTOR *, UINTN *, UINTN *, uint32_t *);
    EFI_STATUS (EFIAPI *AllocatePool)(uint32_t, UINTN, void **);
    EFI_STATUS (EFIAPI *FreePool)(void *);
    void *CreateEvent;
    void *SetTimer;
    void *WaitForEvent;
    void *SignalEvent;
    void *CloseEvent;
    void *CheckEvent;
    void *InstallProtocolInterface;
    void *ReinstallProtocolInterface;
    void *UninstallProtocolInterface;
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE, EFI_GUID *, void **);
    void *Reserved;
    void *RegisterProtocolNotify;
    void *LocateHandle;
    void *LocateDevicePath;
    void *InstallConfigurationTable;
    void *LoadImage;
    void *StartImage;
    void *Exit;
    void *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE, UINTN);
    void *GetNextMonotonicCount;
    void *Stall;
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN, uint64_t, UINTN, CHAR16 *);
    void *ConnectController;
    void *DisconnectController;
    void *OpenProtocol;
    void *CloseProtocol;
    void *OpenProtocolInformation;
    void *ProtocolsPerHandle;
    EFI_STATUS (EFIAPI *LocateHandleBuffer)(uint32_t, EFI_GUID *, void *, UINTN *, EFI_HANDLE **);
    EFI_STATUS (EFIAPI *LocateProtocol)(EFI_GUID *, void *, void **);
    void *InstallMultipleProtocolInterfaces;
    void *UninstallMultipleProtocolInterfaces;
    void *CalculateCrc32;
    void *CopyMem;
    void *SetMem;
    void *CreateEventEx;
} EFI_BOOT_SERVICES;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    uint32_t FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    void *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *ConOut;
    EFI_HANDLE StandardErrorHandle;
    EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *StdErr;
    void *RuntimeServices;
    EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries;
    void *ConfigurationTable;
} EFI_SYSTEM_TABLE;

static EFI_GUID gLoadedImageGuid = { 0x5B1B31A1, 0x9562, 0x11D2, { 0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static EFI_GUID gSimpleFsGuid    = { 0x964E5B22, 0x6459, 0x11D2, { 0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B } };
static EFI_GUID gGopGuid         = { 0x9042A9DE, 0x23DC, 0x4A38, { 0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A } };

void *memset(void *d, int c, size_t n) {
    uint8_t *p = (uint8_t *)d;
    while (n--) *p++ = (uint8_t)c;
    return d;
}
void *memcpy(void *d, const void *s, size_t n) {
    uint8_t *dp = (uint8_t *)d;
    const uint8_t *sp = (const uint8_t *)s;
    while (n--) *dp++ = *sp++;
    return d;
}
static void memzero(void *d, size_t n) { memset(d, 0, n); }

static void con_out(EFI_SYSTEM_TABLE *st, const char *msg) {
    CHAR16 buf[128];
    int i = 0;
    if (!st || !st->ConOut || !st->ConOut->OutputString) return;
    while (msg[i] && i < 126) { buf[i] = (CHAR16)(uint8_t)msg[i]; i++; }
    buf[i] = 0;
    st->ConOut->OutputString(st->ConOut, buf);
}

static int read_kernel_file(EFI_BOOT_SERVICES *bs, EFI_HANDLE image_handle,
                            uint8_t **out, UINTN *out_size) {
    EFI_LOADED_IMAGE_PROTOCOL *li = NULL;
    EFI_STATUS s = bs->HandleProtocol(image_handle, &gLoadedImageGuid, (void **)&li);
    if (EFI_ERROR(s) || !li) return -1;

    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *sfs = NULL;
    s = bs->HandleProtocol(li->DeviceHandle, &gSimpleFsGuid, (void **)&sfs);
    if (EFI_ERROR(s) || !sfs) return -2;

    EFI_FILE_PROTOCOL *root = NULL;
    s = sfs->OpenVolume(sfs, &root);
    if (EFI_ERROR(s) || !root) return -3;

    EFI_FILE_PROTOCOL *file = NULL;
    static CHAR16 path[] = u"\\PrefixOS\\kernel.bin";
    s = root->Open(root, &file, path, EFI_FILE_MODE_READ, 0);
    if (EFI_ERROR(s) || !file) { root->Close(root); return -4; }

    const UINTN cap = 2 * 1024 * 1024;
    void *tmp = NULL;
    s = bs->AllocatePool(EfiLoaderData, cap, &tmp);
    if (EFI_ERROR(s) || !tmp) { file->Close(file); root->Close(root); return -5; }

    UINTN total = 0;
    for (;;) {
        UINTN chunk = 65536;
        if (total + chunk > cap) chunk = cap - total;
        if (chunk == 0) { bs->FreePool(tmp); file->Close(file); root->Close(root); return -6; }
        s = file->Read(file, &chunk, (uint8_t *)tmp + total);
        if (EFI_ERROR(s)) { bs->FreePool(tmp); file->Close(file); root->Close(root); return -7; }
        if (chunk == 0) break;
        total += chunk;
    }
    file->Close(file);
    root->Close(root);
    if (total == 0) { bs->FreePool(tmp); return -8; }
    *out = (uint8_t *)tmp;
    *out_size = total;
    return 0;
}

static void setup_gop(EFI_BOOT_SERVICES *bs, uint32_t *w, uint32_t *h,
                      uint32_t *pitch, uint32_t *bpp, uint32_t *fmt,
                      uint32_t *rm, uint32_t *gm, uint32_t *bm,
                      uint64_t *base, uint64_t *size) {
    *w = *h = *pitch = *bpp = *fmt = *rm = *gm = *bm = 0;
    *base = *size = 0;
    EFI_GRAPHICS_OUTPUT_PROTOCOL *gop = NULL;
    if (EFI_ERROR(bs->LocateProtocol(&gGopGuid, NULL, (void **)&gop)) || !gop || !gop->Mode) return;

    EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = gop->Mode->Info;
    int ok = info && (info->PixelFormat == 0 || info->PixelFormat == 1 || info->PixelFormat == 2) &&
             (info->HorizontalResolution > 0) && (info->VerticalResolution > 0) &&
             gop->Mode->FrameBufferBase != 0;

    if (!ok) {
        uint32_t best = 0xFFFFFFFFu;
        for (uint32_t m = 0; m < gop->Mode->MaxMode && m < 64; m++) {
            UINTN sz = 0;
            EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *mi = NULL;
            if (EFI_ERROR(gop->QueryMode(gop, m, &sz, &mi)) || !mi) continue;
            if ((mi->PixelFormat == 0 || mi->PixelFormat == 1 || mi->PixelFormat == 2) &&
                mi->HorizontalResolution >= 640 && mi->VerticalResolution >= 480) {
                best = m;
                if (mi->HorizontalResolution == 1024 && mi->VerticalResolution == 768) break;
            }
            bs->FreePool(mi);
        }
        if (best != 0xFFFFFFFFu) {
            if (!EFI_ERROR(gop->SetMode(gop, best))) {
                info = gop->Mode->Info;
                ok = info != NULL;
            }
        }
    }
    if (!ok) return;
    *w = info->HorizontalResolution;
    *h = info->VerticalResolution;
    *pitch = info->PixelsPerScanLine ? info->PixelsPerScanLine : info->HorizontalResolution;
    *fmt = info->PixelFormat;
    *rm = info->PixelInformation.RedMask;
    *gm = info->PixelInformation.GreenMask;
    *bm = info->PixelInformation.BlueMask;
    *bpp = (info->PixelFormat == 2) ? 32 : 32;
    *base = gop->Mode->FrameBufferBase;
    *size = gop->Mode->FrameBufferSize;
}

static uint32_t efi_type_to_e820(uint32_t t) {
    switch (t) {
    case EfiLoaderCode:
    case EfiLoaderData:
    case EfiBootServicesCode:
    case EfiBootServicesData:
    case EfiConventionalMemory:
        return 1;
    case EfiACPIReclaimMemory:
        return 3;
    case EfiACPIMemoryNVS:
        return 4;
    case EfiUnusableMemory:
        return 5;
    default:
        return 2;
    }
}

typedef struct __attribute__((packed)) {
    uint64_t base;
    uint64_t len;
    uint32_t type;
    uint32_t acpi;
} e820_entry_t;


static void build_e820(const uint8_t *map, UINTN map_size, UINTN desc_size) {
    uint32_t *count = (uint32_t *)0x5000;
    e820_entry_t *out = (e820_entry_t *)0x5010;
    uint32_t n = 0;
    *count = 0;
    if (desc_size < sizeof(EFI_MEMORY_DESCRIPTOR)) return;
    for (UINTN off = 0; off + sizeof(EFI_MEMORY_DESCRIPTOR) <= map_size; off += desc_size) {
        const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map + off);
        if (!d->NumberOfPages) continue;
        uint64_t base = d->PhysicalStart;
        uint64_t len = d->NumberOfPages * 4096ULL;
        uint32_t type = efi_type_to_e820(d->Type);
        if (n > 0 && out[n - 1].type == type &&
            out[n - 1].base + out[n - 1].len == base) {
            out[n - 1].len += len;
            continue;
        }
        if (n >= 128) break;
        out[n].base = base;
        out[n].len = len;
        out[n].type = type;
        out[n].acpi = 1;
        n++;
    }
    *count = n;
}

static int get_map(EFI_BOOT_SERVICES *bs, uint8_t **map_out, UINTN *size_out,
                   UINTN *desc_size, UINTN *key_out) {
    UINTN size = 0, key = 0, dsize = 0;
    uint32_t dver = 0;
    EFI_STATUS s = bs->GetMemoryMap(&size, NULL, &key, &dsize, &dver);
    if (s != 0 && !EFI_ERROR(s)) return -1;
    if (size == 0) size = 4096;
    size += 4096;
    void *buf = NULL;
    s = bs->AllocatePool(EfiLoaderData, size, &buf);
    if (EFI_ERROR(s) || !buf) return -2;
    for (int tries = 0; tries < 4; tries++) {
        UINTN sz = size;
        s = bs->GetMemoryMap(&sz, (EFI_MEMORY_DESCRIPTOR *)buf, &key, &dsize, &dver);
        if (!EFI_ERROR(s)) {
            *map_out = (uint8_t *)buf;
            *size_out = sz;
            *desc_size = dsize;
            *key_out = key;
            return 0;
        }
        bs->FreePool(buf);
        size = sz + 4096;
        buf = NULL;
        s = bs->AllocatePool(EfiLoaderData, size, &buf);
        if (EFI_ERROR(s) || !buf) return -3;
    }
    bs->FreePool(buf);
    return -4;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *st) {
    EFI_BOOT_SERVICES *bs = st->BootServices;
    bs->SetWatchdogTimer(0, 0, 0, NULL);

    con_out(st, "\r\nPrefixOS UEFI loader starting...\r\n");
    con_out(st, "PrefixOS Loading... please wait\r\n");


    EFI_PHYSICAL_ADDRESS low = 0x4000;
    EFI_STATUS s = bs->AllocatePages(2, EfiLoaderData, 2, &low);
    if (EFI_ERROR(s)) {
        con_out(st, "ERROR: cannot reserve low memory for boot info\r\n");
        for (;;) __asm__ volatile("hlt");
    }

    uint8_t *tmp = NULL;
    UINTN ksize = 0;
    int rr = read_kernel_file(bs, image_handle, &tmp, &ksize);
    if (rr != 0) {
        con_out(st, "ERROR: cannot read \\PrefixOS\\kernel.bin from the ESP\r\n");
        for (;;) __asm__ volatile("hlt");
    }
    if (ksize > 0x190000) {
        bs->FreePool(tmp);
        con_out(st, "ERROR: kernel image is too large\r\n");
        for (;;) __asm__ volatile("hlt");
    }
    UINTN kpages = (ksize + 4095) / 4096;
    EFI_PHYSICAL_ADDRESS kaddr = 0x10000;
    s = bs->AllocatePages(2, EfiLoaderData, kpages, &kaddr);
    if (EFI_ERROR(s)) {
        bs->FreePool(tmp);
        con_out(st, "ERROR: cannot allocate kernel memory at 0x10000\r\n");
        for (;;) __asm__ volatile("hlt");
    }
    memcpy((void *)0x10000, tmp, ksize);
    bs->FreePool(tmp);


    uint32_t fw = 0, fh = 0, fpitch = 0, fbpp = 0, ffmt = 0, rm = 0, gm = 0, bm = 0;
    uint64_t fbase = 0, fsize = 0;
    setup_gop(bs, &fw, &fh, &fpitch, &fbpp, &ffmt, &rm, &gm, &bm, &fbase, &fsize);


    memzero((void *)0x4000, 64);
    uint32_t *bi32 = (uint32_t *)0x4000;
    uint64_t *bi64 = (uint64_t *)0x4000;
    bi32[0] = 0x544F4F42u;
    bi32[1] = 1;
    bi64[1] = fbase;
    bi32[4] = fw;
    bi32[5] = fh;
    bi32[6] = fpitch;
    bi32[7] = fbpp;
    bi32[8] = rm;
    bi32[9] = gm;
    bi32[10] = bm;
    bi32[11] = ffmt;
    bi64[6] = fsize;
    bi64[7] = fbase;


    for (int tries = 0; tries < 4; tries++) {
        uint8_t *map = NULL;
        UINTN msize = 0, mdesc = 0, mkey = 0;
        if (get_map(bs, &map, &msize, &mdesc, &mkey) != 0) {
            con_out(st, "ERROR: GetMemoryMap failed\r\n");
            for (;;) __asm__ volatile("hlt");
        }
        memzero((void *)0x5000, 4096);
        build_e820(map, msize, mdesc);

        s = bs->ExitBootServices(image_handle, mkey);
        if (!EFI_ERROR(s)) break;
        if (tries == 3) {
            con_out(st, "ERROR: ExitBootServices failed\r\n");
            for (;;) __asm__ volatile("hlt");
        }
    }


    void (*kernel_entry)(void) = (void (*)(void))0x10008;
    kernel_entry();
    for (;;) __asm__ volatile("hlt");
    return EFI_SUCCESS;
}
