from hashlib import sha256
import json
from pathlib import Path
import re
import socket

from qemu_test import QemuSystemTest


RAM_SIZE = 0x10000
REGISTERS = ('r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'pc', 'sp', 'ps')
REGISTER_PATTERN = re.compile(
    r'\b(PC|SP|PS|r[0-7])(?:\(fp\))?=0x([0-9a-fA-F]+)'
)


class Cdm16CpuTest(QemuSystemTest):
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

    def check_state(self, expected, step):
        dump = self.vm.cmd('human-monitor-command', command_line='info registers')
        registers = {name.lower(): int(value, 16)
                     for name, value in REGISTER_PATTERN.findall(dump)}
        self.assertEqual(set(registers), set(REGISTERS))
        self.assertDictEqual(registers, dict(zip(REGISTERS, expected[:-1])),
                             f'Registers after step {step}')

        snapshot = Path(self.scratch_file('ram.bin'))
        self.vm.cmd('pmemsave', val=0, size=RAM_SIZE, filename=str(snapshot))
        ram = snapshot.read_bytes()
        self.assertEqual(len(ram), RAM_SIZE)
        self.assertEqual(sha256(ram).hexdigest(), expected[-1],
                         f'RAM after step {step} at PC={registers["pc"]:#06x}')

    def run_program(self, name):
        self.require_accelerator('tcg')
        fixture_path = Path(self.data_file('cdm16', 'programs', name + '.json'))
        fixture = json.loads(fixture_path.read_text(encoding='ascii'))
        image = bytearray(RAM_SIZE)
        for offset, data in fixture['image'].items():
            start = int(offset, 16)
            block = bytes.fromhex(data)
            image[start:start + len(block)] = block
        image_path = Path(self.scratch_file('program.bin'))
        image_path.write_bytes(image)

        gdb_path = Path(self.socket_dir().name) / 'gdb'
        self.vm.set_machine('cdm16,harvard=off')
        self.vm.add_args('-accel', 'tcg', '-S', '-no-shutdown',
                         '-device', f'loader,file={image_path},addr=0,force-raw=on',
                         '-gdb', f'unix:path={gdb_path},server=on,wait=off')
        self.vm.launch()

        with socket.socket(socket.AF_UNIX) as connection:
            connection.settimeout(10)
            connection.connect(str(gdb_path))
            with connection.makefile('rb') as reader:
                self.send_gdb(connection, reader, b'?')
                self.assertIn(self.receive_gdb(connection, reader)[:3],
                              (b'T05', b'S05'))
                # Keep IRQ delivery enabled while single-stepping.
                self.send_gdb(connection, reader, b'Qqemu.sstep:5')
                self.assertEqual(self.receive_gdb(connection, reader), b'OK')

                trace = fixture['trace']
                self.check_state(trace[0], 0)
                for step, expected in enumerate(trace[1:], 1):
                    self.send_gdb(connection, reader, b's')
                    if step == len(trace) - 1:
                        event = self.vm.event_wait('SHUTDOWN', timeout=10)
                        self.assertTrue(event['data']['guest'])
                        self.assertEqual(event['data']['reason'], 'guest-shutdown')
                    else:
                        self.assertIn(self.receive_gdb(connection, reader)[:3],
                                      (b'T05', b'S05'), f'GDB stop at step {step}')
                    self.check_state(expected, step)

        self.vm.cmd('quit')
        self.vm.wait()

    def test_alu_flags(self):
        self.run_program('alu_flags')

    def test_alu_neg(self):
        self.run_program('alu_neg')

    def test_arith(self):
        self.run_program('arith')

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


if __name__ == '__main__':
    QemuSystemTest.main()
