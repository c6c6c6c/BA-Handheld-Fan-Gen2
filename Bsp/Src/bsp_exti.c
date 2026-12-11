
/**
 ***********************************************************************************************************************
 * @file    bsp_exti.c
 * @brief   EXTI 外部中断及低功耗唤醒驱动，实现按键与 USB 输入中断配置及事件回调
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-08-18
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "bsp_exti.h"
#include "bsp_gpio.h"


/* Macro -------------------------------------------------------------------------------------------------------------*/


/* Callback functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_exti_usb_Callback
//  Description: USB 输入检测外部中断回调
//  Param      : None
//  Return     : None
//  Others     : 弱定义接口，可由应用层提供同名函数覆盖；
//               USB_IN 产生有效 EXTI 中断时由中断服务函数调用；
//               可用于 USB 插入检测及解除系统休眠锁定；
//               建议仅设置事件标志，避免在中断中执行耗时操作
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
__weak void bsp_exti_usb_Callback(void){}


/*******************************************************************************
//  Function   : bsp_exti_power_Callback
//  Description: 电源按键外部中断回调
//  Param      : None
//  Return     : None
//  Others     : 弱定义接口，可由应用层提供同名函数覆盖；
//               POWER_SW 产生有效 EXTI 中断时调用；
//               可用于电源按键检测及低功耗唤醒；
//               实际电源控制逻辑由应用层处理
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
__weak void bsp_exti_power_Callback(void){}


/*******************************************************************************
//  Function   : bsp_exti_fan_botton_Callback
//  Description: 风扇按键外部中断回调
//  Param      : None
//  Return     : None
//  Others     : 弱定义接口，可由应用层提供同名函数覆盖；
//               FAN_SW 产生有效 EXTI 中断时调用；
//               对应 PA8 / EXTI Line8；
//               可用于风扇按键事件通知及低功耗唤醒处理；
//               具体业务行为由应用层决定
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
__weak void bsp_exti_fan_botton_Callback(void){}


/*******************************************************************************
//  Function   : bsp_exti_mist_botton_Callback
//  Description: 雾化按键外部中断回调
//  Param      : None
//  Return     : None
//  Others     : 弱定义接口，可由应用层提供同名函数覆盖；
//               MIST_SW 产生有效 EXTI 中断时调用；
//               对应 PB2 / EXTI Line2；
//               可用于雾化按键事件通知及低功耗唤醒处理；
//               具体业务行为由应用层决定
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
__weak void bsp_exti_mist_botton_Callback(void){}


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_exti_sleep_Init
//  Description: 初始化电源按键及 USB 输入 EXTI 事件唤醒
//  Param      : None
//  Return     : None
//  Others     : 配置 POWER_SW 和 USB_IN 对应的 EXTI Line；
//               使用 Event 模式及头文件定义的触发边沿；
//               可配合 WFE 指令实现相应低功耗模式下的事件唤醒；
//               Event 模式本身不会直接执行 CPU 中断回调；
//               当前通过条件编译禁用，不参与实际初始化
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
#if 0
static void bsp_exti_sleep_Init(void)
{
    LL_EXTI_InitTypeDef EXTI_InitStruct = {0};

    /* 使能 EXTI Line，并配置为外部事件模式。 */
    EXTI_InitStruct.LineCommand = ENABLE;
    EXTI_InitStruct.Mode        = LL_EXTI_MODE_EVENT;

    /*
     * 电源按键外部事件：
     * PA7 / EXTI Line7 / 下降沿触发。
     */
    EXTI_InitStruct.Line    = POWER_SW_EXTI_LINE;
    EXTI_InitStruct.Trigger = POWER_SW_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * USB 输入外部事件：
     * PA10 / EXTI Line10 / 上升沿触发。
     */
    EXTI_InitStruct.Line    = USB_IN_EXTI_LINE;
    EXTI_InitStruct.Trigger = USB_IN_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * 配置 GPIO 与 EXTI Line 的映射关系。
     *
     * POWER_SW -> PA7  / EXTI Line7
     * USB_IN   -> PA10 / EXTI Line10
     */
    LL_EXTI_SetEXTISource(POWER_SW_EXTI_CONFIG_PORT,
                          POWER_SW_EXTI_CONFIG_LINE);

    LL_EXTI_SetEXTISource(USB_IN_EXTI_CONFIG_PORT,
                          USB_IN_EXTI_CONFIG_LINE);
}
#endif


/*******************************************************************************
//  Function   : bsp_exti_sleep_it_Init
//  Description: 初始化按键及 USB 输入 EXTI 中断
//  Param      : None
//  Return     : None
//  Others     : 配置 POWER_SW、FAN_SW、MIST_SW 和 USB_IN；
//               使能对应 EXTI Line 并设置为 Interrupt 模式；
//               使用头文件定义的 GPIO 映射及触发边沿；
//               配置 EXTI4_15 共用中断优先级为 2；
//               当前仅显式使能 EXTI4_15_IRQn；
//               EXTI2_3_IRQn 尚未在此函数中使能
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
#if 1
static void bsp_exti_sleep_it_Init(void)
{
    LL_EXTI_InitTypeDef EXTI_InitStruct = {0};

    /* 使能 EXTI Line，并选择外部中断模式。 */
    EXTI_InitStruct.LineCommand = ENABLE;
    EXTI_InitStruct.Mode        = LL_EXTI_MODE_IT;

    /*
     * 电源按键外部中断：
     * PA7 / EXTI Line7 / 下降沿触发。
     */
    EXTI_InitStruct.Line    = POWER_SW_EXTI_LINE;
    EXTI_InitStruct.Trigger = POWER_SW_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * 风扇按键外部中断：
     * PA8 / EXTI Line8 / 下降沿触发。
     */
    EXTI_InitStruct.Line    = FAN_SW_EXTI_LINE;
    EXTI_InitStruct.Trigger = FAN_SW_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * 雾化按键外部中断：
     * PB2 / EXTI Line2 / 下降沿触发。
     */
    EXTI_InitStruct.Line    = MIST_SW_EXTI_LINE;
    EXTI_InitStruct.Trigger = MIST_SW_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * USB 输入检测外部中断：
     * PA10 / EXTI Line10 / 上升沿触发。
     */
    EXTI_InitStruct.Line    = USB_IN_EXTI_LINE;
    EXTI_InitStruct.Trigger = USB_IN_EXTI_TRIGGER;
    LL_EXTI_Init(&EXTI_InitStruct);

    /*
     * 配置 GPIO 与 EXTI Line 的映射关系。
     *
     * POWER_SW -> PA7  / EXTI Line7
     * FAN_SW   -> PA8  / EXTI Line8
     * MIST_SW  -> PB2  / EXTI Line2
     * USB_IN   -> PA10 / EXTI Line10
     */
    LL_EXTI_SetEXTISource(POWER_SW_EXTI_CONFIG_PORT,
                          POWER_SW_EXTI_CONFIG_LINE);

    LL_EXTI_SetEXTISource(FAN_SW_EXTI_CONFIG_PORT,
                          FAN_SW_EXTI_CONFIG_LINE);

    LL_EXTI_SetEXTISource(MIST_SW_EXTI_CONFIG_PORT,
                          MIST_SW_EXTI_CONFIG_LINE);

    LL_EXTI_SetEXTISource(USB_IN_EXTI_CONFIG_PORT,
                          USB_IN_EXTI_CONFIG_LINE);

    /*
     * 配置 EXTI Line4～Line15 共用中断。
     *
     * POWER_SW、FAN_SW 和 USB_IN 均属于该中断组。
     * MIST_SW 使用 EXTI Line2，不属于此中断组。
     */
    NVIC_SetPriority(EXTI4_15_IRQn, 2);
    NVIC_EnableIRQ(EXTI4_15_IRQn);
	
	NVIC_SetPriority(EXTI2_3_IRQn, 2);
    NVIC_EnableIRQ(EXTI2_3_IRQn);
}
#endif


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_exti_Init
//  Description: 初始化板级 EXTI 外部中断及低功耗唤醒功能
//  Param      : None
//  Return     : None
//  Others     : 使能 SYSCFG 外设时钟；
//               配置电源、风扇、雾化按键及 USB 输入的 EXTI；
//               建立 GPIO 端口与 EXTI Line 的映射关系；
//               设置对应的外部中断触发边沿；
//               当前使用 Interrupt 模式初始化；
//               GPIO 输入模式及上下拉由 bsp_gpio_Init() 配置
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
void bsp_exti_Init(void)
{
    /*
     * 使能 SYSCFG 外设时钟。
     * GPIO 与 EXTI Line 的映射配置依赖该时钟。
     */
    LL_APB1_GRP2_EnableClock(LL_APB1_GRP2_PERIPH_SYSCFG);

    /* 初始化按键及 USB 输入外部中断。 */
    bsp_exti_sleep_it_Init();
}


/* Interrupt handlers ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : EXTI4_15_IRQHandler
//  Description: 处理 EXTI Line4～Line15 共用外部中断
//  Param      : None
//  Return     : None
//  Others     : 处理 USB_IN、POWER_SW 和 FAN_SW 中断；
//               检查对应 EXTI 挂起标志；
//               调用各自的应用层事件回调；
//               回调执行完成后清除对应挂起标志；
//               三路中断均使用 EXTI4_15_IRQn
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
void EXTI4_15_IRQHandler(void)
{
    /* USB 输入检测外部中断。 */
    if (LL_EXTI_IsActiveFlag(USB_IN_EXTI_LINE) != RESET)
    {
        bsp_exti_usb_Callback();

        /* 清除 USB 输入 EXTI 挂起标志。 */
        LL_EXTI_ClearFlag(USB_IN_EXTI_LINE);
    }

    /* 电源按键外部中断。 */
    if (LL_EXTI_IsActiveFlag(POWER_SW_EXTI_LINE) != RESET)
    {
        bsp_exti_power_Callback();

        /* 清除电源按键 EXTI 挂起标志。 */
        LL_EXTI_ClearFlag(POWER_SW_EXTI_LINE);
    }

    /* 风扇按键外部中断。 */
    if (LL_EXTI_IsActiveFlag(FAN_SW_EXTI_LINE) != RESET)
    {
        bsp_exti_fan_botton_Callback();

        /* 清除风扇按键 EXTI 挂起标志。 */
        LL_EXTI_ClearFlag(FAN_SW_EXTI_LINE);
    }
}


/*******************************************************************************
//  Function   : EXTI2_3_IRQHandler
//  Description: 处理 EXTI Line2～Line3 共用外部中断
//  Param      : None
//  Return     : None
//  Others     : 当前处理 MIST_SW 对应的 EXTI Line2；
//               检测雾化按键外部中断挂起标志；
//               调用应用层雾化按键事件回调；
//               回调执行完成后清除 EXTI 挂起标志；
//               需确保 EXTI2_3_IRQn 已在其他位置使能
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
void EXTI2_3_IRQHandler(void)
{
    /* 雾化按键外部中断。 */
    if (LL_EXTI_IsActiveFlag(MIST_SW_EXTI_LINE) != RESET)
    {
        bsp_exti_mist_botton_Callback();

        /* 清除雾化按键 EXTI 挂起标志。 */
        LL_EXTI_ClearFlag(MIST_SW_EXTI_LINE);
    }
}


/*******************************************************************************
//  Function   : EXTI0_1_IRQHandler
//  Description: EXTI Line0～Line1 共用外部中断处理函数
//  Param      : None
//  Return     : None
//  Others     : 当前预留空实现；
//               未处理 EXTI Line0 和 Line1 的挂起标志；
//               如需使用对应中断，应补充事件处理及标志清除
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
void EXTI0_1_IRQHandler(void)
{
}
