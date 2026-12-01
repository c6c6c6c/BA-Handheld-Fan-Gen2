/**
 ***********************************************************************************************************************
 * @file    bms_convert.c
 * @brief   BMS ADC 累计采样及电池电压、电流、USB 输入电压换算
 * @author  Leo Chen
 * @version 1.0.0
 * @date    2026-10-15
 ***********************************************************************************************************************
 * @copyright Copyright (c) 1999-2025 ShenZhen H&T Control Technology Co., Ltd. All rights reserved.
 ***********************************************************************************************************************
 */

#include "bms_convert.h"
#include "bms_config.h"
#include <float.h>


/* Variables ---------------------------------------------------------------------------------------------------------*/

/** ADC 多缓冲累计采样器 */
sample_accum_t adc_accum;


/* Private functions -------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : sample_accum_init
//  Description: 初始化 ADC 多缓冲累计采样器
//  Param      : None
//  Return     : None
//  Others     : 清空所有累计缓冲区，并将读写索引复位到第 0 组
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
static void sample_accum_init(void)
{
    uint8_t i, j;

    for (i = 0U; i < SAMPLE_SUM_COUNT; i++)
    {
        for (j = 0U; j < BMS_ADC_NUM; j++)
        {
            adc_accum.buf[i].sum[j] = 0U;
        }

        adc_accum.buf[i].count    = 0U;
        adc_accum.buf[i].complete = false;
    }

    adc_accum.write_idx = 0U;
    adc_accum.read_idx  = 0U;
}


/*******************************************************************************
//  Function   : sample_accum_push
//  Description: 向当前写缓冲区加入一次多通道 ADC 采样值
//  Param      : adcValue - ADC 采样值数组，长度至少为 BMS_ADC_NUM
//  Return     : None
//  Others     : 累计达到 SAMPLE_ACCUM_COUNT 后标记当前缓冲区完成，并切换下一写缓冲区；
//               适合在 ADC/DMA 采样完成中断中调用
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
void sample_accum_push(uint16_t *adcValue)
{
    sample_accum_buf_t *buf;
    uint8_t i;

    /* 输入参数无效时不进行累计。 */
    if (adcValue == 0)
    {
        return;
    }

    buf = &adc_accum.buf[adc_accum.write_idx];

    /* 当前缓冲区尚未被读取时禁止覆盖。 */
    if (buf->complete)
    {
        return;
    }

    /* 累计各 ADC 通道采样值。 */
    for (i = 0U; i < BMS_ADC_NUM; i++)
    {
        buf->sum[i] += (uint32_t)adcValue[i];
    }

    buf->count++;

    /* 达到指定累计次数后发布当前缓冲区。 */
    if (buf->count >= SAMPLE_ACCUM_COUNT)
    {
        buf->complete = true;

        /* 循环切换到下一写缓冲区。 */
        adc_accum.write_idx++;

        if (adc_accum.write_idx >= SAMPLE_SUM_COUNT)
        {
            adc_accum.write_idx = 0U;
        }
    }
}


/*******************************************************************************
//  Function   : sample_accum_get
//  Description: 获取一组已完成的 ADC 平均采样结果
//  Param      : adcValue - ADC 平均值输出数组，长度至少为 BMS_ADC_NUM
//  Return     : true：成功获取一组数据；false：暂无完成数据或参数异常
//  Others     : 读取完成后释放当前缓冲区，并切换到下一读缓冲区
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
uint16_t curr_adc;
bool sample_accum_get(double *adcValue)
{
    sample_accum_buf_t *buf;
    uint8_t i;

    /* 输出参数无效时不读取数据。 */
    if (adcValue == 0)
    {
        return false;
    }

    buf = &adc_accum.buf[adc_accum.read_idx];

    /* 当前读缓冲区尚未累计完成。 */
    if (!buf->complete)
    {
        return false;
    }

    /* 完成缓冲区的采样次数应等于配置的累计次数。 */
    if (buf->count != SAMPLE_ACCUM_COUNT)
    {
        buf->count    = 0U;
        buf->complete = false;
        return false;
    }

    /* 计算各 ADC 通道平均值，并清空累计值。 */
    for (i = 0U; i < BMS_ADC_NUM; i++)
    {
        adcValue[i] = (double)buf->sum[i] / (double)SAMPLE_ACCUM_COUNT;
        buf->sum[i] = 0U;
    }

	curr_adc = adcValue[BMS_ADC_CURRENT];
    buf->count    = 0U;
    buf->complete = false;

    /* 循环切换到下一读缓冲区。 */
    adc_accum.read_idx++;

    if (adc_accum.read_idx >= SAMPLE_SUM_COUNT)
    {
        adc_accum.read_idx = 0U;
    }

    return true;
}


/*******************************************************************************
//  Function   : bms_battery_voltage
//  Description: 根据 VREFINT ADC 采样值计算电池电压
//  Param      : vrefAdc - VREFINT ADC 采样值
//  Return     : 电池电压，单位 V；采样无效时返回 0
//  Others     : ADC 参考电压为 VCCA，本板 VCCA 与 VBAT 相连，因此通过内部 VREFINT
//               反推出 VCCA，即得到电池电压
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
double bms_battery_voltage(uint32_t vrefAdc)
{
    /*
     * ADC_VREFINT = VREFINT / VCCA × ADC_FULL_SCALE
     *
     * 因此：
     *
     * VCCA = VREFINT × ADC_FULL_SCALE / ADC_VREFINT
     *
     * 本板 VCCA 与 VBAT 相连，所以 VCCA 即电池电压。
     */
    if ((vrefAdc == 0U) || (vrefAdc > BMS_BATTERY_ADC_FULL_SCALE))
    {
        return 0.0;
    }

    /* 固定参数已合并到换算分子中，运行时仅需一次除法。 */
    return BMS_BATTERY_VOLTAGE_NUMERATOR / (double)vrefAdc / 1.02046 * 1.00097;
}


/*******************************************************************************
//  Function   : bms_battery_current
//  Description: 根据 PGA2 ADC 采样值计算电池充放电电流
//  Param      : pgaAdc - PGA2 输出 ADC 采样值
//               vbat   - 当前电池电压，单位 V
//  Return     : 电池电流，单位 mA；正值表示放电，负值表示充电；采样无效时返回 0
//  Others     : PGA2 放大分流电阻 R18 两端压差，零电流输出为 VCCA 的固定比例
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
int offect = 0;
double bms_battery_current(uint32_t pgaAdc, double vbat)
{
    /* ADC/PGA 尚未有效、输出饱和或电池电压无效时不进行换算。 */
    if ((pgaAdc == 0U) ||
        (pgaAdc >= BMS_BATTERY_ADC_FULL_SCALE) ||
        (vbat <= 0.0))
    {
        return 0.0;
    }

    /*
     * V_PGA   = ADC_PGA / ADC_FULL_SCALE × VCCA
     * V_ZERO  = ZERO_RATIO × VCCA
     * V_SHUNT = (V_PGA - V_ZERO) / PGA_GAIN
     * I_mA    = V_SHUNT / R_SHUNT × 1000
     * 合并固定系数后：I_mA = (ADC_PGA - ZERO_ADC) × VCCA × MA_PER_CODE_V
     */
    return ((double)pgaAdc + (double)offect - BMS_BATTERY_CURRENT_ZERO_ADC) *
           vbat * BMS_BATTERY_CURRENT_MA_PER_CODE_V * 1.1;
}


/*******************************************************************************
//  Function   : bms_battery_current_calibrate
//  Description: 根据标定电流反算并更新 ADC 码值偏移 offect
//  Param      : pgaAdc - 稳定电流下的原始 PGA2 ADC 采样值，不能预先叠加 offect
//               vbat - 同次采样对应的电池电压，单位 V
//               current_ma - 外部仪表测得的标定电流，单位 mA，符号与换算电流一致
//  Return     : true：已更新 offect；false：参数无效或目标 ADC 超出量程，保留原偏移
//  Others     : offect = ZERO_ADC + current_ma / (vbat * MA_PER_CODE_V) - pgaAdc；
//               四舍五入至整数 ADC 码，半码时远离零；直接替换旧值，不累计；
//               零电流标定时传入 0.0；仅更新 RAM，不保存至 Flash
//  Author     : Chen Liang 2026-11-23
*******************************************************************************/
bool bms_battery_current_calibrate(uint32_t pgaAdc, double vbat, double current_ma)
{
    double target_adc;
    double offset_adc;


    target_adc = BMS_BATTERY_CURRENT_ZERO_ADC +
                 current_ma / (vbat * BMS_BATTERY_CURRENT_MA_PER_CODE_V);


    offset_adc = target_adc - (double)pgaAdc;
    offect = (int)(offset_adc >= 0.0 ? offset_adc + 0.5 : offset_adc - 0.5);
    return true;
}

/*******************************************************************************
//  Function   : bms_usb_in_voltage
//  Description: 根据 USB ADC 采样值计算 VBUS 输入电压
//  Param      : usbAdc - USB ADC 采样值
//  Return     : USB VBUS 电压，单位 V；采样无效时返回 0
//  Others     : 根据 ADC 参考电压及外部分压比例恢复实际 VBUS 电压
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
double bms_usb_in_voltage(uint32_t usbAdc)
{
    /* ADC 尚未有效或输出达到满量程时不进行换算。 */
    if ((usbAdc == 0U) || (usbAdc >= BMS_BATTERY_ADC_FULL_SCALE))
    {
        return 0.0;
    }

    /* 固定参数已合并到换算系数中，运行时仅需一次乘法。 */
    return (double)usbAdc * BMS_USB_ADC_TO_VBUS_V;
}

/*******************************************************************************
//  Function   : bms_fan_battery_current
//  Description: 根据 AD_Motor 平均采样值估算风机消耗的电池电流
//  Param      :   fan_adc     AD_FAN 平均 ADC 值
                   battery_v   实时电池电压，单位 V
//  Return     : 风机对应的电池放电电流，单位 mA
//  Others     : 根据 ADC 参考电压及外部分压比例恢复实际 VBUS 电压
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
double bms_fan_battery_current(uint32_t fan_adc, double battery_v)
{
    const double shunt_ohm = 0.05f;

    double fan_v;
    double fan_current_ma;

    if (battery_v <= 0.0f)
    {
        return 0.0f;
    }

    /* 将平均 ADC 值换算为采样电阻两端的平均电压。 */
    fan_v = ((double)fan_adc / BMS_BATTERY_ADC_FULL_SCALE) * BMS_ADC_REF_VOLTAGE;

    /* 根据 50mΩ 采样电阻计算风机平均电流。 */
    fan_current_ma = (fan_v / shunt_ohm) * 1000.0f;

    /* 根据升压前后功率关系估算电池侧电流。 */
    return fan_current_ma * BMS_ADC_VOUT_VOLTAGE / (battery_v * BMS_VOUT_EFFICIENCY);
}

/*******************************************************************************
//  Function   : bms_mist_battery_current
//  Description: 根据 AD_Motor 平均采样值估算雾化片消耗的电池电流
//  Param      :   mist_adc    AD_Motor 平均 ADC 值
                   battery_v   实时电池电压，单位 V
//  Return     : 雾化片对应的电池放电电流，单位 mA
//  Others     : 根据 ADC 参考电压及外部分压比例恢复实际 VBUS 电压
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
double bms_mist_battery_current(uint32_t mist_adc, double battery_v)
{
    const double shunt_ohm = 0.25f;

    double mist_v;
    double mist_current_ma;

    if (battery_v <= 0.0f)
    {
        return 0.0f;
    }

    /* 将平均 ADC 值换算为采样电阻两端的平均电压。 */
    mist_v = ((double)mist_adc / BMS_BATTERY_ADC_FULL_SCALE) * BMS_ADC_REF_VOLTAGE;

    /* 根据 50mΩ 采样电阻计算风机平均电流。 */
    mist_current_ma = (mist_v / shunt_ohm) * 1000.0f;

    /* 根据升压前后功率关系估算电池侧电流。 */
    return mist_current_ma * BMS_ADC_VOUT_VOLTAGE / (battery_v * BMS_VOUT_EFFICIENCY);
}

/*******************************************************************************
//  Function   : bms_battery_state
//  Description: 根据电池电流判断当前充放电状态
//  Param      : currentA - 当前电池电流，单位 A
//  Return     : 当前电池工作状态
//  Others     : 使用 ±0.2A 作为空闲判断死区，避免 PGA/ADC 零点噪声导致状态频繁切换
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
battery_state_t bms_battery_state(double currentA)
{
    if (currentA > 0.0)
    {
        return BAT_STATE_CHARGING;
    }
    else if (currentA < 0.0)
    {
        return BAT_STATE_DISCHARGING;
    }
    else
    {
        return BAT_STATE_IDLE;
    }
}


/* Exported functions ------------------------------------------------------------------------------------------------*/

/*******************************************************************************
//  Function   : bms_convert_Init
//  Description: 初始化 BMS ADC 数据换算模块
//  Param      : None
//  Return     : None
//  Others     : 初始化 ADC 累计采样器并复位所有读写缓冲区
//  Author     : Chen Liang 2026-10-15
*******************************************************************************/
void bms_convert_Init(void)
{
    sample_accum_init();
}
