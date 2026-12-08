"""Regenerate the CDM-16 CPU fixtures using cocas and cocoemu-server."""

import argparse
from contextlib import contextmanager, suppress
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
from tempfile import TemporaryDirectory
import time


PROGRAM_DIR = Path(__file__).resolve().with_name('programs')
RAM_SIZE = 0x10000
REGISTERS = ('r0', 'r1', 'r2', 'r3', 'r4', 'r5', 'r6', 'r7', 'pc', 'sp', 'ps')
TIMEOUT = 10


class Reference:
    def __init__(self, connection):
        self.connection = connection
        info, _ = self.request('init', target='cdm16',
                               memoryConfiguration='vonNeumann')
        names = [name.lower() for name in info['registerNames']]
        self.names = ['r7' if name == 'fp' else name for name in names]
        if sorted(self.names) != sorted(REGISTERS) or info['ramSize'] != RAM_SIZE:
            raise RuntimeError('Unexpected CDM-16 register or RAM configuration')

    def request(self, action, **fields):
        self.connection.send(json.dumps({'action': action, **fields}))
        events = []
        deadline = time.monotonic() + TIMEOUT
        while (remaining := deadline - time.monotonic()) > 0:
            response = json.loads(self.connection.recv(timeout=remaining))
            if response.get('status') != 'OK':
                raise RuntimeError(f'{action} failed: {response}')
            response_action = response.get('action')
            if response_action == 'debugEvent':
                events.append(response)
            elif response_action == action:
                return response, events
            else:
                raise RuntimeError(f'Unexpected response to {action}: {response}')
        raise TimeoutError(f'No response to {action}')

    def step(self):
        # CDP reports exception entry separately from the next instruction fetch.
        for _ in range(16):
            _, events = self.request('step')
            reason = events[-1].get('reason') if events else None
            if reason == 'exception':
                continue
            if reason in ('fetch', 'halt'):
                return reason
            raise RuntimeError(f'Unexpected reference stop: {reason!r}')
        raise RuntimeError('Reference did not finish exception entry')

    def snapshot(self):
        response, _ = self.request('getRegisters')
        registers = dict(zip(self.names, response['registers'], strict=True))
        response, _ = self.request('getMemory')
        ram = bytes(value & 0xff for value in response['bytes'])
        if len(ram) != RAM_SIZE:
            raise RuntimeError(f'Expected {RAM_SIZE} bytes of RAM, got {len(ram)}')
        return registers, ram


@contextmanager
def reference_server(directory, connect):
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    log_path = directory / 'cocoemu-server.log'
    with log_path.open('w+b') as log:
        with subprocess.Popen(['cocoemu-server', '--port', str(port)],
                              cwd=directory, stdout=log, stderr=subprocess.STDOUT,
                              start_new_session=True) as process:
            try:
                deadline = time.monotonic() + TIMEOUT
                while True:
                    if process.poll() is not None:
                        raise RuntimeError(log_path.read_text(errors='replace').strip()
                                           or 'cocoemu-server exited during startup')
                    try:
                        connection = connect(
                            f'ws://127.0.0.1:{port}', open_timeout=1, close_timeout=1,
                            max_size=4 * 1024 * 1024, proxy=None, ping_interval=None)
                        break
                    except OSError as error:
                        if time.monotonic() >= deadline:
                            raise TimeoutError('Could not connect to cocoemu-server') from error
                        time.sleep(0.05)
                with connection:
                    yield Reference(connection)
            finally:
                try:
                    os.killpg(process.pid, signal.SIGTERM)
                    process.wait(timeout=3)
                except ProcessLookupError:
                    pass
                except subprocess.TimeoutExpired:
                    with suppress(ProcessLookupError):
                        os.killpg(process.pid, signal.SIGKILL)


def generate(source, directory, connect, max_steps):
    binary = directory / 'program.bin'
    reference_image = directory / 'program.img'
    for output in (binary, reference_image):
        subprocess.run(['cocas', '-t', 'cdm16', str(source), '-o', str(output)],
                       cwd=source.parent, check=True, timeout=30)
    data = binary.read_bytes()
    if not 0 < len(data) <= RAM_SIZE:
        raise RuntimeError(f'Invalid binary image size: {len(data)} bytes')
    image = {}
    for address in range(0, len(data), 256):
        block = data[address:address + 256].rstrip(b'\x00')
        if block:
            image[f'{address:04x}'] = block.hex()

    trace = []
    with reference_server(directory, connect) as reference:
        reference.request('load', source='path', path=str(reference_image))
        reference.request('reset')
        reason = reference.step()
        if reason != 'fetch':
            raise RuntimeError(f'Unexpected reference stop after reset: {reason}')
        for step in range(max_steps + 1):
            registers, ram = reference.snapshot()
            if step == 0 and ram != data.ljust(RAM_SIZE, b'\x00'):
                raise RuntimeError('Reference RAM after reset differs from the binary image')
            trace.append([*[registers[name] & 0xffff for name in REGISTERS],
                          sha256(ram).hexdigest()])
            if reason == 'halt':
                return image, trace
            if step == max_steps:
                break
            pc = registers['pc'] & 0xffff
            opcode = ram[pc] | (ram[(pc + 1) & 0xffff] << 8)
            reason = reference.step()
            if reason == 'halt' and opcode != 4:
                raise RuntimeError(f'Reference halted without HALT at PC={pc:#06x}')
    raise RuntimeError(f'Reference did not reach HALT after {max_steps} instructions')


def fixture_text(image, trace):
    segments = json.dumps(image, indent=4).replace('\n', '\n  ')
    rows = ',\n'.join('    ' + json.dumps(step) for step in trace)
    return '{\n  "image": ' + segments + ',\n  "trace": [\n' + rows + '\n  ]\n}\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--programs', default='', metavar='NAMES',
                        help='space-separated program stems; default: all programs')
    parser.add_argument('--max-steps', type=int, default=10000,
                        help='instruction limit for each program (default: 10000)')
    args = parser.parse_args()
    available = {source.stem: source for source in PROGRAM_DIR.glob('*.asm')}
    names = sorted(set(args.programs.split())) if args.programs.strip() else sorted(available)
    unknown = set(names) - available.keys()
    if unknown:
        parser.error('unknown programs: ' + ', '.join(sorted(unknown)))
    if not names or args.max_steps < 1:
        parser.error('at least one program and a positive instruction limit are required')
    for command in ('cocas', 'cocoemu-server'):
        if shutil.which(command) is None:
            parser.error(f'{command} must be available on PATH')
    try:
        from websockets.exceptions import WebSocketException
        from websockets.sync.client import connect
    except ImportError:
        parser.error("install 'websockets>=15' in the Python environment used here")

    generated = {}
    with TemporaryDirectory(prefix='cdm16-fixtures-') as scratch:
        for name in names:
            directory = Path(scratch) / name
            directory.mkdir()
            try:
                image, trace = generate(available[name], directory, connect, args.max_steps)
            except (OSError, ValueError, KeyError, RuntimeError, WebSocketException,
                    subprocess.SubprocessError) as error:
                parser.exit(1, f'{name}: {error}\n')
            generated[name] = fixture_text(image, trace)
            print(f'{name}: {len(trace) - 1} instructions', flush=True)

    updated = 0
    with TemporaryDirectory(prefix='.cdm16-fixtures-', dir=PROGRAM_DIR) as staging:
        for name, result in generated.items():
            fixture = PROGRAM_DIR / f'{name}.json'
            if fixture.exists() and fixture.read_bytes() == result.encode('ascii'):
                continue
            pending = Path(staging) / fixture.name
            pending.write_text(result, encoding='ascii')
            pending.replace(fixture)
            updated += 1
    print(f'Updated {updated} of {len(generated)} fixtures.')


if __name__ == '__main__':
    sys.exit(main())
