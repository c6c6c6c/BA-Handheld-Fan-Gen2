
/**
 ***********************************************************************************************************************
 * @file    bsp_exti.h
 * @brief   EXTI 外部中断及低功耗唤醒接口，定义按键及 USB 输入检测配置
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-08-18
 ***********************************************************************************************************************
 * @note
 *         1. POWER_SW 使用 PA7，对应 EXTI Line7，下降沿触发。
 *         2. FAN_SW   使用 PA8，对应 EXTI Line8，下降沿触发。
 *         3. MIST_SW  使用 PB2，对应 EXTI Line2，下降沿触发。
 *         4. USB_IN   使用 PA10，对应 EXTI Line10，上升沿触发。
 *         5. EXTI 引脚映射、触发模式及中断配置由 bsp_exti.c 实现。
 *         6. 低功耗唤醒可采用 EXTI Event/WFE 或 Interrupt/WFI，
 *            具体方式取决于底层配置及 MCU 低功耗模式。
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

#ifndef __BSP_EXTI_H
#define __BSP_EXTI_H


/* Includes ----------------------------------------------------------------------------------------------------------*/

#include "main.h"


/* Macro -------------------------------------------------------------------------------------------------------------*/

/* Power button EXTI configuration -----------------------------------------------------------------------------------*/

/**
 * @brief 电源按键 EXTI 配置
 * @note  POWER_SW 使用 PA7，对应 EXTI Line7。
 *
 *        检测下降沿，用于电源按键事件及低功耗唤醒。
 *
 *        引脚输入模式及上下拉由 GPIO 初始化模块配置。
 *        EXTI 中断或事件模式由 bsp_exti.c 决定。
 */
#define POWER_SW_EXTI_LINE              LL_EXTI_LINE_7
#define POWER_SW_EXTI_TRIGGER           LL_EXTI_TRIGGER_FALLING
#define POWER_SW_EXTI_CONFIG_PORT       LL_EXTI_CONFIG_PORTA
#define POWER_SW_EXTI_CONFIG_LINE       LL_EXTI_CONFIG_LINE7


/* Fan button EXTI configuration -------------------------------------------------------------------------------------*/

/**
 * @brief 风扇按键 EXTI 配置
 * @note  FAN_SW 使用 PA8，对应 EXTI Line8。
 *
 *        检测下降沿，用于风扇按键触发及外部唤醒。
 *
 *        实际能否作为低功耗唤醒源，
 *        取决于 EXTI 中断使能及低功耗模式配置。
 */
#define FAN_SW_EXTI_LINE                LL_EXTI_LINE_8
#define FAN_SW_EXTI_TRIGGER             LL_EXTI_TRIGGER_FALLING
#define FAN_SW_EXTI_CONFIG_PORT         LL_EXTI_CONFIG_PORTA
#define FAN_SW_EXTI_CONFIG_LINE         LL_EXTI_CONFIG_LINE8


/* Mist button EXTI configuration ------------------------------------------------------------------------------------*/

/**
 * @brief 雾化按键 EXTI 配置
 * @note  MIST_SW 使用 PB2，对应 EXTI Line2。
 *
 *        检测下降沿，用于雾化按键触发及外部唤醒。
 *
 *        GPIO 输入模式与上下拉配置由 BSP GPIO 模块完成。
 */
#define MIST_SW_EXTI_LINE               LL_EXTI_LINE_2
#define MIST_SW_EXTI_TRIGGER            LL_EXTI_TRIGGER_FALLING
#define MIST_SW_EXTI_CONFIG_PORT        LL_EXTI_CONFIG_PORTB
#define MIST_SW_EXTI_CONFIG_LINE        LL_EXTI_CONFIG_LINE2


/* USB input EXTI configuration --------------------------------------------------------------------------------------*/

/**
 * @brief USB 输入检测及低功耗唤醒 EXTI 配置
 * @note  USB_IN 使用 PA10，对应 EXTI Line10。
 *
 *        检测 USB 输入信号上升沿，
 *        可用于 USB 插入事件检测及系统低功耗唤醒。
 *
 *        当前只配置上升沿触发。
 *        若需要响应 USB 拔出事件，
 *        应增加下降沿触发或通过软件周期读取输入电平。
 */
#define USB_IN_EXTI_LINE                LL_EXTI_LINE_10
#define USB_IN_EXTI_TRIGGER             LL_EXTI_TRIGGER_RISING
#define USB_IN_EXTI_CONFIG_PORT         LL_EXTI_CONFIG_PORTA
#define USB_IN_EXTI_CONFIG_LINE         LL_EXTI_CONFIG_LINE10


/* Function declarations ---------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bsp_exti_Init
//  Description: 初始化按键及 USB 输入 EXTI 外部中断配置
//  Param      : None
//  Return     : None
//  Others     : 配置 POWER_SW、FAN_SW、MIST_SW 及 USB_IN 的 EXTI 映射；
//               设置对应 GPIO 端口和触发边沿；
//               配置所需 EXTI 中断或事件使能；
//               根据底层实现配置 NVIC 中断；
//               GPIO 输入模式及上下拉由 bsp_gpio_Init() 提前配置；
//               具体唤醒行为由 EXTI 模式及 MCU 低功耗配置决定
//  Author     : Chen Liang 2026-08-18
*******************************************************************************/
void bsp_exti_Init(void);


#endif /* __BSP_EXTI_H */
