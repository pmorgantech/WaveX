#include "usb_host_storage.hpp"

#include "config/hardware_config.h"
#if WAVEX_DAISY_USB_HOST_ENABLED && WAVEX_DAISY_SD_CARD_ENABLED && \
    (WAVEX_DAISY_SD_CARD_BACKEND == 1)
#include "daisy_seed.h"
#include "ff_gen_drv.h"
#include "sd_sdio.h"
#include "usbh_msc.h"
#include "usbh_msc_scsi.h"

#include <cstring>
extern "C" {
extern USBH_HandleTypeDef hUsbHostHS;
}
namespace WaveX::Storage::UsbHostStorage {
namespace {
daisy::USBHostHandle host;
FATFS filesystem;
char path[4]{};
bool initialized = false, failed = false, linked = false, mounted = false;
uint32_t generation = 0;
// USB DMA only ever sees this non-cacheable, aligned sector. CPU copies into
// FatFS buffers, which may be unaligned/cached; no neighbour-line invalidation.
alignas(32) DMA_BUFFER_MEM_SECTION uint8_t sector_buffer[512];
DSTATUS Status(BYTE lun) {
    return host.IsDeviceConnected() && host.IsActiveClass(USBH_MSC_CLASS) &&
                   USBH_MSC_UnitIsReady(&hUsbHostHS, lun)
               ? STA_PROTECT
               : STA_NOINIT;
}
DRESULT Read(BYTE lun, BYTE* out, DWORD sector, UINT count) {
    if (!out || !count || lun || (Status(lun) & STA_NOINIT))
        return RES_NOTRDY;
    MSC_LUNTypeDef info{};
    if (USBH_MSC_GetLUNInfo(&hUsbHostHS, lun, &info) != USBH_OK ||
        info.capacity.block_size != 512 || sector >= info.capacity.block_nbr ||
        count > info.capacity.block_nbr - sector)
        return RES_PARERR;
    for (UINT i = 0; i < count; ++i) {
        if (USBH_MSC_Read(&hUsbHostHS, lun, sector + i, sector_buffer, 1) != USBH_OK ||
            !USBH_MSC_UnitIsReady(&hUsbHostHS, lun))
            return RES_ERROR;
        std::memcpy(out + 512u * i, sector_buffer, 512);
    }
    return RES_OK;
}
DRESULT Write(BYTE, const BYTE*, DWORD, UINT) {
    return RES_WRPRT;
}
DRESULT Ioctl(BYTE lun, BYTE cmd, void* out) {
    if (Status(lun) & STA_NOINIT)
        return RES_NOTRDY;
    if (cmd == CTRL_SYNC)
        return RES_OK;
    MSC_LUNTypeDef info{};
    if (!out || USBH_MSC_GetLUNInfo(&hUsbHostHS, lun, &info) != USBH_OK)
        return RES_ERROR;
    if (cmd == GET_SECTOR_COUNT)
        *static_cast<DWORD*>(out) = info.capacity.block_nbr;
    else if (cmd == GET_SECTOR_SIZE)
        *static_cast<WORD*>(out) = info.capacity.block_size;
    else if (cmd == GET_BLOCK_SIZE)
        *static_cast<DWORD*>(out) = 1;
    else
        return RES_PARERR;
    return RES_OK;
}
const Diskio_drvTypeDef driver{Status, Status, Read, Write, Ioctl};
void Disconnected(void*) {
    mounted = false;
    ++generation;
    f_mount(nullptr, "1:", 0);
}
void Connected(void*) {
    ++generation;
}
}  // namespace
void Pump() {
    if (failed)
        return;
    if (!initialized) {
        // Reserve SD first even with no card inserted; USB must never claim 0:.
        if (!SdSdio::ReserveDrive()) {
            failed = true;
            return;
        }
        daisy::USBHostHandle::Config config;
        config.connect_callback = Connected;
        config.disconnect_callback = Disconnected;
        config.error_callback = Disconnected;
        if (host.Init(config) != daisy::USBHostHandle::Result::OK ||
            host.RegisterClass(USBH_MSC_CLASS) != daisy::USBHostHandle::Result::OK) {
            failed = true;
            return;
        }
        // Vendor bring-up uses priority zero; audio DMA retains precedence.
        HAL_NVIC_SetPriority(OTG_HS_IRQn, 8, 0);
        HAL_NVIC_SetPriority(OTG_HS_EP1_IN_IRQn, 8, 0);
        HAL_NVIC_SetPriority(OTG_HS_EP1_OUT_IRQn, 8, 0);
        initialized = true;
    }
    host.Process();
    if (!host.IsDeviceConnected() || !host.IsActiveClass(USBH_MSC_CLASS) || !host.GetReady())
        return;
    if (!linked) {
        if (FATFS_LinkDriver(&driver, path) != 0) {
            failed = true;
            return;
        }
        linked = true;
        if (std::strcmp(path, "1:/")) {
            FATFS_UnLinkDriver(path);
            failed = true;
            return;
        }
    }
    if (!mounted)
        mounted = f_mount(&filesystem, "1:", 1) == FR_OK;
}
bool Ready() {
    return initialized && !failed && mounted && host.IsDeviceConnected() && host.GetReady();
}
ReadResult ReadSector(uint32_t sector, uint8_t* out) {
    if (!Ready())
        return ReadResult::Error;
    const auto result = USBH_MSC_SCSI_Read(&hUsbHostHS, 0, sector, sector_buffer, 1);
    if (result == USBH_BUSY)
        return ReadResult::Busy;
    if (result != USBH_OK)
        return ReadResult::Error;
    std::memcpy(out, sector_buffer, 512);
    return ReadResult::Done;
}
void AbortRead() {
    // Reset retires DMA without waiting in the vendor halt loop. This host is
    // quarantined until reboot; FS_INTERNAL CDC is a different controller.
    HAL_NVIC_DisableIRQ(OTG_HS_IRQn);
    HAL_NVIC_DisableIRQ(OTG_HS_EP1_IN_IRQn);
    HAL_NVIC_DisableIRQ(OTG_HS_EP1_OUT_IRQn);
    __HAL_RCC_USB_OTG_HS_FORCE_RESET();
    __DSB();
    __HAL_RCC_USB_OTG_HS_RELEASE_RESET();
    failed = true;
    mounted = false;
    ++generation;
}
uint32_t Generation() {
    return generation;
}
}  // namespace WaveX::Storage::UsbHostStorage
#else
namespace WaveX::Storage::UsbHostStorage {
void Pump() {}
ReadResult ReadSector(uint32_t, uint8_t*) {
    return ReadResult::Error;
}
void AbortRead() {}
bool Ready() {
    return false;
}
uint32_t Generation() {
    return 0;
}
}  // namespace WaveX::Storage::UsbHostStorage
#endif
