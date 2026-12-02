CDM-16 CPU fixtures
===================

Each assembly program has a JSON fixture with its assembled image and the
expected CPU and RAM state at reset and after every instruction, including
HALT. The tests use the fixtures directly and run offline.

The programs were assembled with ``cocas -t cdm16 PROGRAM.asm -o PROGRAM.bin``.
The image records nonzero portions of the 64 KiB binary as hex bytes at hex
offsets. Unspecified bytes are zero.

The traces were recorded with ``cocoemu-server`` in von Neumann mode from
the corresponding ``PROGRAM.img`` assembled by cocas. Each trace row has
the unsigned values of R0 through R7, PC, SP and PS, followed by the
SHA-256 of all 64 KiB of RAM in ascending address order.

Regenerating fixtures
---------------------

Run the following command from the QEMU source directory after editing
the assembly programs::

  python3 tests/functional/cdm16/generate_fixtures.py

To update only specific programs, pass their names without ``.asm``::

  python3 tests/functional/cdm16/generate_fixtures.py --programs "alu_neg arith"

The generator requires ``cocas`` and ``cocoemu-server`` on ``PATH``, and
the ``websockets>=15`` package in the Python environment running it. It
starts a temporary reference server locally and only updates JSON files
after all selected programs have reached HALT.
