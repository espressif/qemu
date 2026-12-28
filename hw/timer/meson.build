system_ss.add(when: 'CONFIG_A9_GTIMER', if_true: files('a9gtimer.c'))
system_ss.add(when: 'CONFIG_ALLWINNER_A10_PIT', if_true: files('allwinner-a10-pit.c'))
system_ss.add(when: 'CONFIG_ARM_MPTIMER', if_true: files('arm_mptimer.c'))
system_ss.add(when: 'CONFIG_ARM_TIMER', if_true: files('arm_timer.c'))
system_ss.add(when: 'CONFIG_ARM_V7M', if_true: files('armv7m_systick.c'))
system_ss.add(when: 'CONFIG_ASPEED_SOC', if_true: files('aspeed_timer.c'))
system_ss.add(when: 'CONFIG_CADENCE', if_true: files('cadence_ttc.c'))
system_ss.add(when: 'CONFIG_CMSDK_APB_DUALTIMER', if_true: files('cmsdk-apb-dualtimer.c'))
system_ss.add(when: 'CONFIG_CMSDK_APB_TIMER', if_true: files('cmsdk-apb-timer.c'))
system_ss.add(when: 'CONFIG_RENESAS_TMR', if_true: files('renesas_tmr.c'))
system_ss.add(when: 'CONFIG_RENESAS_CMT', if_true: files('renesas_cmt.c'))
system_ss.add(when: 'CONFIG_DIGIC', if_true: files('digic-timer.c'))
system_ss.add(when: 'CONFIG_EXYNOS4', if_true: files('exynos4210_mct.c'))
system_ss.add(when: 'CONFIG_EXYNOS4', if_true: files('exynos4210_pwm.c'))
system_ss.add(when: 'CONFIG_GRLIB', if_true: files('grlib_gptimer.c'))
system_ss.add(when: 'CONFIG_HPET', if_true: files('hpet.c'))
system_ss.add(when: 'CONFIG_I8254', if_true: files('i8254_common.c', 'i8254.c'))
system_ss.add(when: 'CONFIG_IMX', if_true: files('imx_epit.c'))
system_ss.add(when: 'CONFIG_IMX', if_true: files('imx_gpt.c'))
system_ss.add(when: 'CONFIG_MIPS_CPS', if_true: files('mips_gictimer.c'))
system_ss.add(when: 'CONFIG_MSF2', if_true: files('mss-timer.c'))
system_ss.add(when: 'CONFIG_NPCM7XX', if_true: files('npcm7xx_timer.c'))
system_ss.add(when: 'CONFIG_NRF51_SOC', if_true: files('nrf51_timer.c'))
system_ss.add(when: 'CONFIG_PXA2XX_TIMER', if_true: files('pxa2xx_timer.c'))
system_ss.add(when: 'CONFIG_RASPI', if_true: files('bcm2835_systmr.c'))
system_ss.add(when: 'CONFIG_SH_TIMER', if_true: files('sh_timer.c'))
system_ss.add(when: 'CONFIG_SLAVIO', if_true: files('slavio_timer.c'))
system_ss.add(when: 'CONFIG_SSE_COUNTER', if_true: files('sse-counter.c'))
system_ss.add(when: 'CONFIG_SSE_TIMER', if_true: files('sse-timer.c'))
system_ss.add(when: 'CONFIG_STELLARIS_GPTM', if_true: files('stellaris-gptm.c'))
system_ss.add(when: 'CONFIG_STM32F2XX_TIMER', if_true: files('stm32f2xx_timer.c'))
system_ss.add(when: 'CONFIG_XILINX', if_true: files('xilinx_timer.c'))
system_ss.add(when: 'CONFIG_XTENSA_ESP32', if_true: files('esp32_frc_timer.c', 'esp32_timg.c'))
system_ss.add(when: 'CONFIG_RISCV_ESP32C3', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c'
))
system_ss.add(when: 'CONFIG_RISCV_ESP32C5', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32c5_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32c5_systimer.c',
))

system_ss.add(when: 'CONFIG_RISCV_ESP32H4', if_true: files(
  'esp_timg.c',
  'esp32c3_timg.c',
  'esp32h4_timg.c',
  'esp_systimer.c',
  'esp32c3_systimer.c',
  'esp32h4_systimer.c',
))
system_ss.add(when: 'CONFIG_RISCV_ESP32C61', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32c61_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32c61_systimer.c',
))
system_ss.add(when: 'CONFIG_RISCV_ESP32P4', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32p4_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32p4_systimer.c',
))
system_ss.add(when: 'CONFIG_RISCV_ESP32S31', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32p4_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32p4_systimer.c',
))
system_ss.add(when: 'CONFIG_RISCV_ESP32C6', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32c6_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32c6_systimer.c',
))
system_ss.add(when: 'CONFIG_RISCV_ESP32H2', if_true: files(
    'esp_timg.c',
    'esp32c3_timg.c',
    'esp32h2_timg.c',
    'esp_systimer.c',
    'esp32c3_systimer.c',
    'esp32h2_systimer.c',
))
system_ss.add(when: 'CONFIG_XTENSA_ESP32S3', if_true: files(
    'esp_timg.c',
    'esp32s3_timg.c',
    'esp_systimer.c',
    'esp32s3_systimer.c'
))
specific_ss.add(when: 'CONFIG_IBEX', if_true: files('ibex_timer.c'))
system_ss.add(when: 'CONFIG_SIFIVE_PWM', if_true: files('sifive_pwm.c'))

specific_ss.add(when: 'CONFIG_AVR_TIMER16', if_true: files('avr_timer16.c'))
