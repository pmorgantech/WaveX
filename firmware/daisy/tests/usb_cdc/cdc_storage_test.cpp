#include "usb/cdc_storage.h"

#include <gtest/gtest.h>

#include "usb/cdc_allocation.h"
#include "usbd_ctlreq.h"

namespace {
USBD_HandleTypeDef* configuring;
uint8_t rx[2][CDC_DATA_HS_MAX_PACKET_SIZE];
int8_t InitInterface() {
    return static_cast<int8_t>(USBD_CDC_SetRxBuffer(configuring, rx[configuring->id]));
}
int8_t DeInitInterface() {
    return 0;
}
USBD_CDC_ItfTypeDef interface = {InitInterface, DeInitInterface, nullptr, nullptr, nullptr};

void Configure(USBD_HandleTypeDef& device, uint8_t id) {
    device = {};
    device.id = id;
    device.dev_speed = id == DEVICE_FS ? USBD_SPEED_FULL : USBD_SPEED_HIGH;
    device.pUserData[0] = &interface;
    configuring = &device;
    ASSERT_EQ(USBD_CDC.Init(&device, 0), USBD_OK);
}
}  // namespace

TEST(UsbCdcStorage, BothDevicesReconfigureWithoutSharingOrRetainingClassState) {
    wavex_cdc_storage_init();
    USBD_HandleTypeDef fs{}, hs{};
    Configure(fs, DEVICE_FS);
    Configure(hs, DEVICE_HS);
    ASSERT_NE(fs.pClassData, hs.pClassData);
    auto* const original = static_cast<USBD_CDC_HandleTypeDef*>(fs.pClassData);
    auto* const other = static_cast<USBD_CDC_HandleTypeDef*>(hs.pClassData);
    other->TxState = 73;
    for (int i = 0; i < 100; ++i) {
        original->TxState = 99;
        original->data[0] = 0xabcdef;
        ASSERT_EQ(USBD_CDC.DeInit(&fs, 0), USBD_OK);
        EXPECT_EQ(fs.pClassData, nullptr);
        Configure(fs, DEVICE_FS);
        ASSERT_EQ(fs.pClassData, original);
        EXPECT_EQ(original->TxState, 0u);
        EXPECT_EQ(original->data[0], 0u);
        EXPECT_EQ(original->RxBuffer, rx[DEVICE_FS]);
        EXPECT_EQ(other->TxState, 73u);
    }
    EXPECT_EQ(USBD_CDC.DeInit(&hs, 0), USBD_OK);
    EXPECT_EQ(USBD_CDC.DeInit(&fs, 0), USBD_OK);
}

TEST(UsbCdcStorage, RejectsWrongOwnerSizeAndReleaseWithoutDisturbingDevice) {
    wavex_cdc_storage_init();
    USBD_HandleTypeDef first{}, impostor{}, invalid{};
    Configure(first, DEVICE_FS);
    void* const storage = first.pClassData;
    EXPECT_EQ(wavex_cdc_acquire(&impostor, sizeof(USBD_CDC_HandleTypeDef)), nullptr);
    EXPECT_EQ(wavex_cdc_acquire(&first, 1), nullptr);
    invalid.id = 2;
    EXPECT_EQ(wavex_cdc_acquire(&invalid, sizeof(USBD_CDC_HandleTypeDef)), nullptr);
    wavex_cdc_release(&impostor, storage);
    wavex_cdc_release(&first, &invalid);
    EXPECT_EQ(wavex_cdc_acquire(&impostor, sizeof(USBD_CDC_HandleTypeDef)), nullptr);
    EXPECT_EQ(wavex_cdc_acquire(&first, sizeof(USBD_CDC_HandleTypeDef)), storage);
    EXPECT_EQ(USBD_CDC.DeInit(&first, 0), USBD_OK);
    EXPECT_EQ(wavex_cdc_acquire(&impostor, sizeof(USBD_CDC_HandleTypeDef)), storage);
}

TEST(UsbCdcStorage, ConfigurationRetryAfterMissingReceiveBufferReusesItsOwnRecord) {
    wavex_cdc_storage_init();
    USBD_HandleTypeDef device{};
    auto incomplete = interface;
    incomplete.Init = DeInitInterface;  // no receive buffer installed
    device.pUserData[0] = &incomplete;
    EXPECT_EQ(USBD_CDC.Init(&device, 0), USBD_EMEM);
    void* const retained = device.pClassData;
    ASSERT_NE(retained, nullptr);
    device.pUserData[0] = &interface;
    configuring = &device;
    EXPECT_EQ(USBD_CDC.Init(&device, 0), USBD_OK);
    EXPECT_EQ(device.pClassData, retained);
    EXPECT_EQ(USBD_CDC.DeInit(&device, 0), USBD_OK);
}

extern "C" {
uint8_t usbd_mode = 0;
USBD_StatusTypeDef USBD_LL_OpenEP(USBD_HandleTypeDef*, uint8_t, uint8_t, uint16_t) {
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_CloseEP(USBD_HandleTypeDef*, uint8_t) {
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef*, uint8_t, uint8_t*, uint32_t) {
    return USBD_OK;
}
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef*, uint8_t, uint8_t*, uint32_t) {
    return USBD_OK;
}
uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef*, uint8_t) {
    return 0;
}
USBD_StatusTypeDef USBD_CtlSendData(USBD_HandleTypeDef*, uint8_t*, uint32_t) {
    return USBD_OK;
}
USBD_StatusTypeDef USBD_CtlPrepareRx(USBD_HandleTypeDef*, uint8_t*, uint32_t) {
    return USBD_OK;
}
void USBD_CtlError(USBD_HandleTypeDef*, USBD_SetupReqTypedef*) {}
}
