#pragma once
#include <cstdint>
struct SDMMC_TypeDef {
    uint32_t STA = 0;
};
struct SD_HandleTypeDef {
    SDMMC_TypeDef* Instance;
    uint32_t State = 0, ErrorCode = 0;
};
struct SDMMC_CmdInitTypeDef {
    uint32_t Argument, CmdIndex, Response, WaitForInterrupt, CPSM;
};
extern unsigned sd_resets;
constexpr int SDMMC1_IRQn = 1;
constexpr uint32_t SDMMC_RESPONSE_SHORT = 1, SDMMC_WAIT_NO = 0, SDMMC_CPSM_ENABLE = 1;
constexpr uint32_t SDMMC_CMD_WRITE_SINGLE_BLOCK = 24, SDMMC_CMD_SEND_STATUS = 13;
constexpr uint32_t SDMMC_FLAG_DCRCFAIL = 1, SDMMC_FLAG_DTIMEOUT = 2, SDMMC_FLAG_RXOVERR = 4,
                   SDMMC_FLAG_TXUNDERR = 8, SDMMC_FLAG_IDMATE = 16, SDMMC_FLAG_DATAEND = 32;
constexpr uint32_t HAL_SD_STATE_RESET = 0;
enum HAL_StatusTypeDef { HAL_OK, HAL_ERROR };
enum HAL_SD_CardStateTypeDef { HAL_SD_CARD_TRANSFER, HAL_SD_CARD_PROGRAMMING };
inline void __DSB() {}
inline void HAL_NVIC_DisableIRQ(int) {}
inline void HAL_NVIC_EnableIRQ(int) {}
inline void HAL_NVIC_ClearPendingIRQ(int) {}
inline uint32_t NVIC_GetEnableIRQ(int) {
    return 1;
}
inline void SCB_CleanDCache_by_Addr(uint32_t*, unsigned) {}
#define __HAL_RCC_SDMMC1_FORCE_RESET() (++sd_resets)
#define __HAL_RCC_SDMMC1_RELEASE_RESET() ((void)0)
extern "C" {
void SDMMC_SendCommand(SDMMC_TypeDef*, SDMMC_CmdInitTypeDef*);
uint32_t SDMMC_GetCmdResp1(SDMMC_TypeDef*, uint32_t, uint32_t);
HAL_StatusTypeDef HAL_SD_WriteBlocks_DMA(SD_HandleTypeDef*, const uint8_t*, uint32_t, uint32_t);
void HAL_SD_IRQHandler(SD_HandleTypeDef*);
HAL_SD_CardStateTypeDef HAL_SD_GetCardState(SD_HandleTypeDef*);
}
