cdm16_target = 'cdm16-softmmu'
cdm16_inc = include_directories('../../../target/cdm16')
cdm16_sources = files(
  '../../../target/cdm16/cpu.c',
  '../../../target/cdm16/translate.c',
  '../../../target/cdm16/trans/trans-0001.c',
  'test-cdm16.c',
  'stubs.c',
)

cdm16_unit = executable('test-cdm16', cdm16_sources, genh,
                        config_target_h[cdm16_target],
                        config_devices_h[cdm16_target],
                        include_directories: cdm16_inc,
                        c_args: ['-DCOMPILING_PER_TARGET',
                                 '-DCONFIG_TARGET="cdm16-softmmu-config-target.h"',
                                 '-DTARGET_ARCH_PREFIX=target_cdm16',
                                 '-DCONFIG_DEVICES="cdm16-softmmu-config-devices.h"'],
                        dependencies: [qemuutil, qom, hwcore])

test('test-cdm16', cdm16_unit, args: ['--tap', '-k'],
     protocol: 'tap', suite: ['unit', 'cdm16-unit'])
