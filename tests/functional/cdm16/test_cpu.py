from contextlib import contextmanager
from hashlib import sha256
import json
from pathlib import Path
import re
import socket
import struct
from time import monotonic, sleep

from qemu.machine.qtest import QEMUQtestProtocol
from qemu_test import QemuSystemTest


RAM_SIZE = 0x10000
REGISTERS = ('r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'pc', 'sp', 'ps')
REGISTER_PATTERN = re.compile(
    r'\b(PC|SP|PS|r[0-7])(?:\(fp\))?=0x([0-9a-fA-F]+)'
)


class Cdm16Test(QemuSystemTest):
    def launch_program(self, vm, image, *args, harvard=False):
        self.require_accelerator('tcg')
        image_path = Path(self.scratch_file('program.bin'))
        image_path.write_bytes(image)

        vm.set_machine(f'cdm16,harvard={"on" if harvard else "off"}')
        vm.add_args('-accel', 'tcg', '-S', '-no-shutdown',
                    '-device', f'loader,file={image_path},addr=0,force-raw=on',
                    *args)
        vm.launch()

    def read_registers(self, vm):
        dump = vm.cmd('human-monitor-command', command_line='info registers')
        registers = {name.lower(): int(value, 16)
                     for name, value in REGISTER_PATTERN.findall(dump)}
        self.assertEqual(set(registers), set(REGISTERS))
        return registers

    def read_memory(self, vm, addr, size):
        snapshot = Path(self.scratch_file('ram.bin'))
        vm.cmd('pmemsave', val=addr, size=size, filename=str(snapshot))
        ram = snapshot.read_bytes()
        self.assertEqual(len(ram), size)
        return ram

    def wait_for_halt(self, vm):
        event = vm.event_wait('SHUTDOWN', timeout=10)
        self.assertTrue(event['data']['guest'])
        self.assertEqual(event['data']['reason'], 'guest-shutdown')

    def send_gdb(self, connection, reader, command):
        packet = b'$' + command + f'#{sum(command) & 0xff:02x}'.encode('ascii')
        connection.sendall(packet)
        self.assertEqual(reader.read(1), b'+', f'GDB did not acknowledge {command!r}')

    def receive_gdb(self, connection, reader):
        self.assertEqual(reader.read(1), b'$')
        payload = bytearray()
        while (byte := reader.read(1)) != b'#':
            self.assertTrue(byte, 'GDB disconnected during a reply')
            payload.extend(byte)
        self.assertEqual(int(reader.read(2), 16), sum(payload) & 0xff)
        connection.sendall(b'+')
        return payload

    @contextmanager
    def gdb_connection(self, path):
        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(10)
            connection.connect(str(path))
            with connection.makefile('rb') as reader:
                self.send_gdb(connection, reader, b'?')
                self.assert_gdb_stop(connection, reader)
                yield connection, reader

    def assert_gdb_stop(self, connection, reader, message=None):
        self.assertIn(self.receive_gdb(connection, reader)[:3],
                      (b'T05', b'S05'), message)


class Cdm16CpuTest(Cdm16Test):
    def check_state(self, expected, step):
        registers = self.read_registers(self.vm)
        self.assertDictEqual(registers, dict(zip(REGISTERS, expected[:-1])),
                             f'Registers after step {step}')

        ram = self.read_memory(self.vm, 0, RAM_SIZE)
        self.assertEqual(sha256(ram).hexdigest(), expected[-1],
                         f'RAM after step {step} at PC={registers["pc"]:#06x}')

    def run_program(self, name):
        fixture_path = Path(self.data_file('cdm16', 'programs', name + '.json'))
        fixture = json.loads(fixture_path.read_text(encoding='ascii'))
        image = bytearray(RAM_SIZE)
        for offset, data in fixture['image'].items():
            start = int(offset, 16)
            block = bytes.fromhex(data)
            image[start:start + len(block)] = block
        gdb_path = Path(self.socket_dir().name) / 'gdb'
        self.launch_program(self.vm, image,
                            '-gdb', f'unix:path={gdb_path},server=on,wait=off')

        with self.gdb_connection(gdb_path) as (connection, reader):
            # Keep IRQ delivery enabled while single-stepping.
            self.send_gdb(connection, reader, b'Qqemu.sstep:5')
            self.assertEqual(self.receive_gdb(connection, reader), b'OK')

            trace = fixture['trace']
            self.check_state(trace[0], 0)
            for step, expected in enumerate(trace[1:], 1):
                self.send_gdb(connection, reader, b's')
                if step == len(trace) - 1:
                    self.wait_for_halt(self.vm)
                else:
                    self.assert_gdb_stop(connection, reader,
                                         f'GDB stop at step {step}')
                self.check_state(expected, step)

        self.vm.cmd('quit')
        self.vm.wait()

    def test_alu_flags(self):
        self.run_program('alu_flags')

    def test_alu_neg(self):
        self.run_program('alu_neg')

    def test_arith(self):
        self.run_program('arith')

    def test_branch_conditions(self):
        self.run_program('branch_conditions')

    def test_carry_alu_flags(self):
        self.run_program('carry_alu_flags')

    def test_complex_conditions(self):
        self.run_program('complex_conditions')

    def test_control(self):
        self.run_program('control')

    def test_example(self):
        self.run_program('example')

    def test_flow_control(self):
        self.run_program('flow_control')

    def test_frame_pointer(self):
        self.run_program('frame_pointer')

    def test_instruction_variants(self):
        self.run_program('instruction_variants')

    def test_logic_operations_flags(self):
        self.run_program('logic_operations_flags')

    def test_macro(self):
        self.run_program('macro')

    def test_memory_1(self):
        self.run_program('memory_1')

    def test_memory_2(self):
        self.run_program('memory_2')

    def test_memory_3(self):
        self.run_program('memory_3')

    def test_push_pop(self):
        self.run_program('push_pop')

    def test_reg_transfer(self):
        self.run_program('reg_transfer')

    def test_template(self):
        self.run_program('template')


class Cdm16MachineTest(Cdm16Test):
    def launch_words(self, vm, sections, *args, harvard=False):
        # Hand-encoded words also allow reserved opcodes and odd addresses.
        image = bytearray(RAM_SIZE)
        for addr, words in sections.items():
            struct.pack_into(f'<{len(words)}H', image, addr, *words)
        self.launch_program(vm, image, *args, harvard=harvard)

    def assert_registers(self, vm, **expected):
        registers = self.read_registers(vm)
        self.assertEqual({name: registers[name] for name in expected}, expected)

    def assert_frame(self, vm, sp, pc, ps):
        self.assertEqual(self.read_memory(vm, sp, 4), struct.pack('<HH', pc, ps))

    def test_reserved_instructions(self):
        reserved = {
            0x0000: 'ZERO',
            0x0001: 'reserved opcode',
            0x0002: 'reserved opcode',
            0x0003: 'reserved opcode',
            0x0010: 'reserved bits in the system group',
            0x1e00: 'reserved shift operation',
            0x2058: 'reserved register operation',
            0x4040: 'reserved move operation',
            0x4840: 'reserved compare operation',
            0x5200: 'reserved memory operation',
            0x5900: 'reserved unary operation',
            0x9000: 'reserved immediate operation',
        }
        for insn, name in reserved.items():
            with self.subTest(opcode=f'{insn:#06x}', name=name), \
                 self.get_vm() as vm:
                self.launch_words(vm, {
                    0: (0x100, 0x8008),
                    3 * 4: (0x80, 0x0002),  # Invalid instruction vector
                    0x80: (0x0004,),        # HALT in exception handler
                    0x100: (0x2010, 0x0200,  # LDI r0, 0x200
                            0x2028,          # STSP r0
                            insn, 0x0004),  # Fault, then HALT if it was ignored
                })
                vm.cmd('cont')
                self.wait_for_halt(vm)
                self.assert_registers(vm, pc=0x82, sp=0x1fc, ps=0x0002)
                self.assert_frame(vm, 0x1fc, 0x106, 0x8008)

    def test_alignment_faults(self):
        cases = (
            ('STSP', 1, (0x2029,)),         # STSP r1
            ('STPC', 2, (0x2049,)),         # STPC r1
            ('JSR', 2, (0x0008, 0x0101)),  # JSR to an odd address
        )
        for name, vector, insns in cases:
            with self.subTest(insn=name), self.get_vm() as vm:
                self.launch_words(vm, {
                    0: (0x100, 0x8008),
                    vector * 4: (0x80, 0x0002),
                    0x80: (0x0004,),
                    0x100: (0x2010, 0x0200,  # LDI r0, 0x200
                            0x2028,          # STSP r0
                            0x2011, 0x0101,  # LDI r1, 0x101
                            *insns, 0x0004),
                })
                vm.cmd('cont')
                self.wait_for_halt(vm)
                self.assert_registers(vm, pc=0x82, sp=0x1fc, ps=0x0002)
                self.assert_frame(vm, 0x1fc, 0x10a, 0x8008)

    def test_odd_reset_pc(self):
        gdb_path = Path(self.socket_dir().name) / 'gdb'
        for pc in (0x101, 0xffff):
            with self.subTest(pc=f'{pc:#06x}'), self.get_vm() as vm:
                self.launch_words(vm, {
                    0: (pc, 0x8008),
                    2 * 4: (0x80, 0x0002),  # Unaligned PC vector
                    0x80: (0x0004,),
                }, '-gdb', f'unix:path={gdb_path},server=on,wait=off')

                with self.gdb_connection(gdb_path) as (connection, reader):
                    self.send_gdb(connection, reader, b's')
                    self.assert_gdb_stop(connection, reader)
                    self.assert_registers(vm, pc=0x80, sp=0xfffc, ps=0x0002)
                    self.assert_frame(vm, 0xfffc, pc, 0x8008)

    def test_double_fault(self):
        self.launch_words(self.vm, {
            0: (0x100, 0x8008),
            4 * 4: (0x80, 0x0002),  # Double fault vector
            7 * 4: (0x81, 0x0004),  # INT 7 vector with an odd handler PC
            0x80: (0x0004,),
            0x100: (0x2010, 0x0200,  # LDI r0, 0x200
                    0x2028,          # STSP r0
                    0x8007, 0x0004),  # INT 7; HALT
        })
        self.vm.cmd('cont')
        self.wait_for_halt(self.vm)
        self.assert_registers(self.vm, pc=0x82, sp=0x1fc, ps=0x0002)
        self.assert_frame(self.vm, 0x1fc, 0x108, 0x8008)

    def test_bad_double_fault_vector(self):
        gdb_path = Path(self.socket_dir().name) / 'gdb'
        for vector in (4, 7):
            with self.subTest(vector=vector), self.get_vm() as vm:
                self.launch_words(vm, {
                    0: (0x100, 0x8008),
                    4 * 4: (0x81, 0x0002),  # Double fault vector with an odd PC
                    7 * 4: (0x83, 0x0004),  # INT 7 vector with an odd PC
                    0x100: (0x8000 | vector, 0x0004),  # INT vector; HALT
                }, '-gdb', f'unix:path={gdb_path},server=on,wait=off')

                with self.gdb_connection(gdb_path) as (connection, reader):
                    self.send_gdb(connection, reader, b's')
                    self.assert_gdb_stop(connection, reader)
                    self.assert_registers(vm, pc=0x102, sp=0, ps=0x8008)
                    self.assert_frame(vm, 0xfffc, 0x102, 0x8008)

                vm.cmd('quit')
                vm.wait()
                self.assertIn('CDM16: CRITICAL FAULT', vm.get_log())

    def test_debugger_sets_pc(self):
        gdb_path = Path(self.socket_dir().name) / 'gdb'
        self.launch_words(self.vm, {
            0: (0x80, 0x8008),
            0x80: (0x0004,),
            0x100: (0x2010, 0x1234, 0x0004),  # LDI r0, 0x1234; HALT
        }, '-gdb', f'unix:path={gdb_path},server=on,wait=off')
        self.assert_registers(self.vm, pc=0x80, ps=0x8008)

        with self.gdb_connection(gdb_path) as (connection, reader):
            self.send_gdb(connection, reader, b'c10100')
            self.wait_for_halt(self.vm)
            self.assert_registers(self.vm, pc=0x106, r0=0x1234)

    def test_incomplete_reset_vector(self):
        # Map only the PC word of the reset vector.
        for uart in (False, True):
            with self.subTest(uart=uart), self.get_vm() as vm:
                serial = ('-device', 'cdm_uart') if uart else ()
                self.launch_program(vm, b'\x00\x01',
                                    '-machine', 'memory-backend=ram',
                                    '-object', 'memory-backend-ram,id=ram,size=2',
                                    *serial)
                self.assert_registers(vm, pc=0, ps=0, sp=0)

    def test_harvard_memory(self):
        self.launch_words(self.vm, {
            0: (0x100, 0),
            0x100: (0x2010, 0xffff,  # LDI r0, 0xffff
                    0x2011, 0x1234,  # LDI r1, 0x1234
                    0x5181,          # STW r0, r1
                    0x5002,          # LDW r0, r2
                    0x50c3,          # LCW r0, r3
                    0x0004),         # HALT
            0xfffe: (0x5600,),
        }, harvard=True)
        self.assertTrue(self.vm.cmd('qom-get', path='/machine', property='harvard'))
        self.vm.cmd('cont')
        self.wait_for_halt(self.vm)
        self.assert_registers(self.vm, r2=0x1234, r3=0x0056)
        self.assertEqual(self.read_memory(self.vm, 0, 2), b'\x00\x01')
        self.assertEqual(self.read_memory(self.vm, 0xffff, 2), b'\x56\x12')
        self.assertEqual(self.read_memory(self.vm, 0x1ffff, 1), b'\x34')

    @contextmanager
    def qtest_connection(self, path):
        qtest = QEMUQtestProtocol(address=str(path))
        try:
            qtest.settimeout(10)
            qtest.connect()
            yield qtest
        finally:
            qtest.close()

    def set_irq(self, qtest, name, pin, level):
        self.assertEqual(qtest.cmd(f'set_irq_in /machine/cpu {name} {pin} {level}'),
                         'OK\n')

    def set_vector(self, qtest, vector):
        for bit in range(16):
            self.set_irq(qtest, 'irq-vector', bit, (vector >> bit) & 1)

    def wait_for_pc(self, vm, pc):
        deadline = monotonic() + 10
        while monotonic() < deadline:
            if self.read_registers(vm)['pc'] == pc:
                return
            sleep(0.01)
        self.fail(f'CPU did not reach PC={pc:#06x}')

    def test_wait_for_irq(self):
        qtest_path = Path(self.socket_dir().name) / 'qtest'
        sections = {
            0: (0x100, 0x8008),
            0x3fff * 4: (0x80, 0x0002),  # Highest external IRQ vector
            0x80: (0x0004,),
            0x100: (0x2010, 0x0200,  # LDI r0, 0x200
                    0x2028,          # STSP r0
                    0x0005, 0x0004),  # WAIT; HALT
        }
        for log_guest_errors in (False, True):
            with self.subTest(log_guest_errors=log_guest_errors), \
                 self.get_vm() as vm:
                log_args = ('-d', 'guest_errors') if log_guest_errors else ()
                self.launch_words(vm, sections,
                                  '-qtest', f'unix:{qtest_path},server=on,wait=off',
                                  *log_args)

                with self.qtest_connection(qtest_path) as qtest:
                    vm.cmd('cont')
                    self.wait_for_pc(vm, 0x108)
                    self.assert_registers(vm, pc=0x108, sp=0x200)
                    for vector in (4, 0x4000, 0x3fff):
                        self.set_vector(qtest, vector)
                        self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)
                    self.wait_for_halt(vm)
                    self.assert_registers(vm, pc=0x82, sp=0x1fc, ps=0x0002)
                    self.assert_frame(vm, 0x1fc, 0x108, 0x8008)

                vm.cmd('quit')
                vm.wait()
                for vector in (4, 0x4000):
                    message = f'invalid external IRQ vector {vector:#06x}'
                    self.assertEqual(message in vm.get_log(), log_guest_errors,
                                     message)

    def test_wait_masks_irq(self):
        qtest_path = Path(self.socket_dir().name) / 'qtest'
        self.launch_words(self.vm, {
            0: (0x100, 0x0008),  # IRQs start disabled
            5 * 4: (0x80, 0x0002),
            0x80: (0x0004,),
            0x100: (0x0005, 0x0004),  # WAIT; HALT
        }, '-qtest', f'unix:{qtest_path},server=on,wait=off')

        with self.qtest_connection(qtest_path) as qtest:
            self.set_vector(qtest, 5)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)
            self.vm.cmd('cont')
            self.wait_for_pc(self.vm, 0x102)
            self.assert_registers(self.vm, pc=0x102, sp=0, ps=0x0008)
            self.assertEqual(self.vm.cmd('query-status')['status'], 'running')

    def test_external_irq_latches_vector(self):
        qtest_path = Path(self.socket_dir().name) / 'qtest'
        self.launch_words(self.vm, {
            0: (0x100, 0x0008),  # IRQs start disabled
            5 * 4: (0x80, 0x0002),
            6 * 4: (0x90, 0x0004),
            0x80: (0x0004,),
            0x90: (0x0004,),
            0x100: (0x2010, 0x0200,  # LDI r0, 0x200
                    0x2028,          # STSP r0
                    0x0006,          # EI
                    0xfc00,          # BR to the next instruction, ending the TB
                    0x0004),         # HALT
        }, '-qtest', f'unix:{qtest_path},server=on,wait=off')

        with self.qtest_connection(qtest_path) as qtest:
            self.set_vector(qtest, 6)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 0)
            self.set_vector(qtest, 5)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)
            self.set_vector(qtest, 6)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)

            self.vm.cmd('cont')
            self.wait_for_halt(self.vm)
            self.assert_registers(self.vm, pc=0x82, sp=0x1fc, ps=0x0002)
            self.assert_frame(self.vm, 0x1fc, 0x10a, 0x8008)

    def test_external_irq_during_single_step(self):
        gdb_path = Path(self.socket_dir().name) / 'gdb'
        qtest_path = gdb_path.with_name('qtest')
        self.launch_words(self.vm, {
            0: (0x100, 0x8008),
            5 * 4: (0x80, 0x0002),
            0x80: (0x0009,),  # RTI
            0x100: (0x2010, 0x1234, 0x0004),  # LDI r0, 0x1234; HALT
        }, '-gdb', f'unix:path={gdb_path},server=on,wait=off',
           '-qtest', f'unix:{qtest_path},server=on,wait=off')

        with self.qtest_connection(qtest_path) as qtest, \
             self.gdb_connection(gdb_path) as (connection, reader):
            self.set_vector(qtest, 5)
            self.set_irq(qtest, 'unnamed-gpio-in', 0, 1)

            # SSTEP_ENABLE | SSTEP_NOIRQ | SSTEP_NOTIMER
            self.send_gdb(connection, reader, b'Qqemu.sstep:7')
            self.assertEqual(self.receive_gdb(connection, reader), b'OK')
            self.send_gdb(connection, reader, b's')
            self.assert_gdb_stop(connection, reader)
            self.assert_registers(self.vm, pc=0x104, sp=0, ps=0x8008, r0=0x1234)

            # Enable IRQ delivery. The pending IRQ stops at the handler entry.
            self.send_gdb(connection, reader, b'Qqemu.sstep:5')
            self.assertEqual(self.receive_gdb(connection, reader), b'OK')
            self.send_gdb(connection, reader, b's')
            self.assert_gdb_stop(connection, reader)
            self.assert_registers(self.vm, pc=0x80, sp=0xfffc, ps=0x0002)
            self.assert_frame(self.vm, 0xfffc, 0x104, 0x8008)

            self.set_irq(qtest, 'unnamed-gpio-in', 0, 0)
            self.send_gdb(connection, reader, b's')
            self.assert_gdb_stop(connection, reader)
            self.assert_registers(self.vm, pc=0x104, sp=0, ps=0x8008)

            self.send_gdb(connection, reader, b's')
            self.wait_for_halt(self.vm)


if __name__ == '__main__':
    QemuSystemTest.main()
