
/**
 ***********************************************************************************************************************
 * @file    app_display.h
 * @brief   AiP650E 显示应用层接口，定义显示状态及周期刷新任务
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-21
 ***********************************************************************************************************************
 */

#ifndef _APP_DISPLAY_H_
#define _APP_DISPLAY_H_

#include <stdbool.h>
#include <stdint.h>

#include "aip650e.h"


/* Macro  ------------------------------------------------------------------------------------------------------------*/
/* 故障显示相关配置。 */
#define APP_DISPLAY_FAULT_NUM         7U
#define APP_DISPLAY_FAULT_BLINK_MS    500U
#define APP_DISPLAY_FAULT_CHAR        15U

typedef enum
{
    APP_DISPLAY_CLOSE,
    APP_DISPLAY_FUNC,
    APP_DISPLAY_SOC_BLINK_QUICK,
    APP_DISPLAY_SOC_BLINK_SLOW,
}display_state_t;


/* Typedef -----------------------------------------------------------------------------------------------------------*/

/**
 * @brief AIP650E DIG1 段码枚举
 */
typedef enum
{
    SEG1_A  = (1U << 3),      /**< A 段 */
    SEG1_B  = (1U << 5),      /**< B 段 */
    SEG1_C  = (1U << 4),      /**< C 段 */
    SEG1_D  = (1U << 6),      /**< D 段 */
    SEG1_E  = (1U << 1),      /**< E 段 */
    SEG1_F  = (1U << 2),      /**< F 段 */
    SEG1_G  = (1U << 0),      /**< G 段 */
    SEG1_DP = (1U << 7)      /**< 小数点段，待硬件确认 */
} aip650e_segment1_t;


/**
 * @brief AIP650E DIG2 段码枚举
 */
typedef enum
{
    SEG2_A  = (1U << 0),      /**< A 段 */
    SEG2_B  = (1U << 5),      /**< B 段 */
    SEG2_C  = (1U << 4),      /**< C 段 */
    SEG2_D  = (1U << 1),      /**< D 段 */
    SEG2_E  = (1U << 2),      /**< E 段 */
    SEG2_F  = (1U << 6),      /**< F 段 */
    SEG2_G  = (1U << 3),      /**< G 段 */
    SEG2_DP = (1U << 7)       /**< 小数点段，待硬件确认 */
} aip650e_segment2_t;

/**
 * @brief 应用层显示状态
 * @note  使用联合体保存数字、功能图标及原始显示状态数据。
 *        showNum[0] 用于 COM4 显示控制；
 *        showNum[1]、showNum[2] 分别用于 DIG1、DIG2 数字显示。
 */
typedef union
{
    uint8_t data[AIP650E_COM_COUNT];   /**< 显示状态原始数据数组 */

    struct
    {
        uint8_t showNum[3];            /**< 数字显示数据，取值由应用层定义 */
        uint8_t mist           : 1;    /**< 雾化功能图标状态 */
        uint8_t cooling        : 3;    /**< 制冷功能图标状态 */
        uint8_t percentageIcon : 1;    /**< 百分比图标状态 */
        uint8_t fanIcon        : 1;    /**< 风扇图标状态 */
        uint8_t reserved       : 2;    /**< 保留位 */
    } bit;

} app_display_t;


/* External variables ------------------------------------------------------------------------------------------------*/

/** 应用层显示状态，供其他业务模块更新显示内容 */
extern app_display_t display;

/** AiP650E 显示驱动实例，保存目标控制参数及 COM1~COM4 显示数据 */
extern aip650e_t aip650e;


/* Function declarations ---------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : app_display_Init
//  Description: 初始化 AiP650E 显示应用模块
//  Param      : None
//  Return     : None
//  Others     : 初始化底层两线通信及显示芯片，并写入默认显示控制参数
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_display_Init(void);


/*******************************************************************************
//  Function   : app_display_convert
//  Description: 将应用层显示状态转换为 AiP650E 显示寄存器数据
//  Param      : None
//  Return     : None
//  Others     : 根据数字及功能图标状态生成 COM1~COM4 显示数据，
//               数字超过 0~9 时熄灭对应数码管
//  Author     : Chen Liang 2026-10-21
*******************************************************************************/
void app_display_convert(void);


/*******************************************************************************
//  Function   : app_display_task
//  Description: 执行 AiP650E 显示刷新及控制状态同步
//  Param      : None
//  Return     : None
//  Others     : 正常情况下仅更新变化的显示数据及控制参数；
//               每隔约 1000ms 强制重新写入控制寄存器及全部 COM 数据
//  Author     : Chen Liang 2026-10-22
*******************************************************************************/
void app_display_task(void);


#endif /* _APP_DISPLAY_H_ */
