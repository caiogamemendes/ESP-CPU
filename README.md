# ESP-CPU
A simulated CPU to be ran on an ESP32. tested only on the S3 N16R8 variant, but runs on all S3 chips with a 108 × 108 framebuffer that streams graphics to a PC over USB.

Currently a WIP. only AI uses were to convert my CPU emulator fromm Python to C++ and creating the host script.

Quick Specs

• Registers: R1, R2, R3 (16-bit unsigned: 0 to 65535)
• RAM: 0 – 49151 (General storage)
• VRAM: 49152 – 60815 (108 × 108 screen pixels in RGB565)
• Limits: 1024 lines max (64 chars per line)

Instruction Set


Opcode	Usage	What it does
LDI	LDI R1 50	Loads a number into a register
RIN	RIN 50 100	Writes a number directly to RAM address 100
RIR	RIR R1 R2	Writes R1 into the RAM address stored in R2
ROU	ROU R1 100	Reads RAM address 100 into R1
ADD	ADD R1 R2 R3	R3 = R1 + R2
SUB	SUB R1 R2 R3	R3 = R1 - R2
MUL	MUL R1 R2 R3	R3 = R1 * R2
DIV	DIV R1 R2 R3	R3 = R1 / R2
JMP	JMP 5	Jumps to line 5 (0-indexed)
JMP	JMP 5 10	Jumps to line 5 ten times (loop)
DIS	DIS R1	Prints R1 to the PC terminal
DRW	DRW	Sends the 108×108 screen to the PC
IMG	IMG pic.png	Asks the PC to load an image onto the screen
HLT	HLT	Stops the program

run host.py to send the prog.txt file and recieve data back
