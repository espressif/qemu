# FIXME extra_args should accept files()
gen = [
  decodetree.process('insn16.decode', extra_args: ['--static-decode=decode_insn16', '--insnwidth=16']),
  decodetree.process('insn32.decode', extra_args: '--static-decode=decode_insn32'),
  decodetree.process('xthead.decode', extra_args: '--static-decode=decode_xthead'),
  decodetree.process('XVentanaCondOps.decode', extra_args: '--static-decode=decode_XVentanaCodeOps'),
  decodetree.process('xesploop.decode', extra_args: '--static-decode=decode_xesploop'),
  decodetree.process('xespv2p2.decode', extra_args: '--static-decode=decode_xespv2p2'),
]

riscv_ss = ss.source_set()
riscv_ss.add(gen)
riscv_ss.add(files(
  'cpu.c',
  'cpu_helper.c',
  'csr.c',
  'fpu_helper.c',
  'gdbstub.c',
  'op_helper.c',
  'vector_helper.c',
  'vector_internals.c',
  'bitmanip_helper.c',
  'translate.c',
  'm128_helper.c',
  'crypto_helper.c',
  'zce_helper.c',
  'vcrypto_helper.c',
  'esp_pie_helper.c'
))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32C3', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32C5', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32C6', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32C61', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32P4', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32S31', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32H4', if_true: files('esp_cpu.c'))
riscv_ss.add(when: 'CONFIG_RISCV_ESP32H2', if_true: files('esp_cpu.c'))

riscv_system_ss = ss.source_set()
riscv_system_ss.add(files(
  'arch_dump.c',
  'pmp.c',
  'debug.c',
  'monitor.c',
  'machine.c',
  'pmu.c',
  'th_csr.c',
  'time_helper.c',
  'riscv-qmp-cmds.c',
))

subdir('tcg')
subdir('kvm')

target_arch += {'riscv': riscv_ss}
target_system_arch += {'riscv': riscv_system_ss}
