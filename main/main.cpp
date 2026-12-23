#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"

#define UART_PORT    UART_NUM_0
#define UART_BAUD    921600
#define RX_BUF_SIZE  2048
#define EOF_MARKER   '\x04'

#define MAX_LINES    1024
#define MAX_LEN      64

#define RAM_SIZE     65536
#define VIDEO_START  49152
#define SCREEN_W     108
#define SCREEN_H     108
#define VIDEO_WORDS  (SCREEN_W * SCREEN_H)
#define VIDEO_END    (VIDEO_START + VIDEO_WORDS)

static uint16_t *RAM = NULL;
static char (*instructions)[MAX_LEN] = NULL;
static size_t instruction_count = 0;

void init_uart(void) {
    uart_config_t uart_config;
    memset(&uart_config, 0, sizeof(uart_config));
    uart_config.baud_rate = UART_BAUD;
    uart_config.data_bits = UART_DATA_8_BITS;
    uart_config.parity    = UART_PARITY_DISABLE;
    uart_config.stop_bits = UART_STOP_BITS_1;
    uart_config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;

    uart_driver_install(UART_PORT, RX_BUF_SIZE * 2, 0, 0, NULL, 0);
    uart_param_config(UART_PORT, &uart_config);
    uart_set_pin(UART_PORT, 43, 44, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
}

void uart_send_str(const char *msg) {
    uart_write_bytes(UART_PORT, msg, strlen(msg));
}

int parse_reg(const char *tok) {
    if (tok == NULL || tok[0] != 'R' || tok[1] == '\0') return -1;
    char *endptr;
    long idx = strtol(tok + 1, &endptr, 10);
    if (*endptr != '\0' || idx < 1 || idx > 8) return -1;
    return (int)(idx - 1);
}


void send_video_frame(void) {
    uart_send_str("FRAME\n");
    uart_write_bytes(UART_PORT, (const char *)&RAM[VIDEO_START], VIDEO_WORDS * sizeof(uint16_t));
}

void receive_instructions_over_uart(void) {
    memset(instructions, 0, MAX_LINES * MAX_LEN);
    instruction_count = 0;
    size_t char_idx = 0;
    uint8_t byte;

    char cmd_buf[16];
    memset(cmd_buf, 0, sizeof(cmd_buf));
    size_t cmd_idx = 0;
    while (1) {
        int len = uart_read_bytes(UART_PORT, &byte, 1, pdMS_TO_TICKS(50));
        if (len > 0) {
            if (byte == '\n') {
                cmd_buf[cmd_idx] = '\0';
                if (strcmp(cmd_buf, "PING") == 0) {
                    uart_send_str("READY_FOR_FILE\n");
                    break;
                }
                cmd_idx = 0;
            } else if (byte != '\r' && cmd_idx < sizeof(cmd_buf) - 1) {
                cmd_buf[cmd_idx++] = (char)byte;
            }
        }
    }

    while (1) {
        int len = uart_read_bytes(UART_PORT, &byte, 1, pdMS_TO_TICKS(100));
        if (len > 0) {
            if (byte == EOF_MARKER) {
                if (char_idx > 0 && instruction_count < MAX_LINES) {
                    instructions[instruction_count][char_idx] = '\0';
                    instruction_count++;
                }
                break;
            } else if (byte == '\n') {
                if (instruction_count < MAX_LINES) {
                    instructions[instruction_count][char_idx] = '\0';
                    instruction_count++;
                    char_idx = 0;
                }
            } else if (byte != '\r' && char_idx < MAX_LEN - 1) {
                instructions[instruction_count][char_idx++] = (char)byte;
            }
        }
    }
}

void run_cpu(void) {
    memset(RAM, 0, RAM_SIZE * sizeof(uint16_t));
    uint16_t registers[9];
    memset(registers, 0, sizeof(registers));
    int jumpcounter = 0;
    int jumpnumber = 0;
    size_t PC = 0;
    uint32_t steps = 0;
    bool video_dirty = false;
    char msg_buf[128];

    while (PC < instruction_count) {
        steps++;
        if (steps % 5000 == 0) {
            vTaskDelay(1);
        }

        char line_copy[MAX_LEN];
        strncpy(line_copy, instructions[PC], MAX_LEN);
        line_copy[MAX_LEN - 1] = '\0';

        char *words[8];
        memset(words, 0, sizeof(words));
        int word_count = 0;
        char *tok = strtok(line_copy, " \t\r\n");
        while (tok != NULL && word_count < 8) {
            words[word_count++] = tok;
            tok = strtok(NULL, " \t\r\n");
        }

        if (word_count == 0 || words[0][0] == '#' || strncmp(words[0], "//", 2) == 0) {
            PC++;
            continue;
        }

        if (strcmp(words[0], "HLT") == 0) {
            break;
        }

        if (strcmp(words[0], "DRW") == 0) {
            send_video_frame();
            video_dirty = false;
            uint8_t ack_byte;
            while (uart_read_bytes(UART_PORT, &ack_byte, 1, pdMS_TO_TICKS(2000)) > 0) {
                if (ack_byte == '\n') {
                    break;
                }
            }
            PC++;
            continue;
        }

        if (strcmp(words[0], "IMG") == 0) {
            const char *img_start = strstr(instructions[PC], "IMG");
            if (img_start != NULL) {
                img_start += 3;
                while (*img_start == ' ' || *img_start == '\t') img_start++;
                snprintf(msg_buf, sizeof(msg_buf), "REQ_IMG %s\n", img_start);
                uart_send_str(msg_buf);

                uint8_t *dst = (uint8_t *)&RAM[VIDEO_START];
                size_t total_bytes = VIDEO_WORDS * sizeof(uint16_t);
                size_t received = 0;
                while (received < total_bytes) {
                    int r = uart_read_bytes(UART_PORT, dst + received, total_bytes - received, pdMS_TO_TICKS(1000));
                    if (r > 0) received += r;
                    else break;
                }
                video_dirty = true;
            }
            PC++;
            continue;
        }

        if (strcmp(words[0], "RIR") == 0) {
            int r1 = parse_reg(words[1]);
            int r2 = parse_reg(words[2]);
            if (word_count < 3 || r1 < 0 || r2 < 0) {
                uart_send_str("OUT: Invalid RAM address\n");
                break;
            }
            uint16_t addr = registers[r2];
            RAM[addr] = registers[r1];
            if (addr >= VIDEO_START && addr < VIDEO_END) {
                video_dirty = true;
            }
            PC++;
            continue;
        }

        if (strcmp(words[0], "RIN") == 0) {
            if (word_count < 3) {
                uart_send_str("OUT: Invalid RAM address\n");
                break;
            }
            uint16_t val = (uint16_t)atoi(words[1]);
            int addr = atoi(words[2]);
            if (addr < 0 || addr >= RAM_SIZE) {
                uart_send_str("OUT: Invalid RAM address\n");
                break;
            }
            RAM[addr] = val;
            if (addr >= VIDEO_START && addr < VIDEO_END) {
                video_dirty = true;
            }
            PC++;
            continue;
        }

        if (strcmp(words[0], "ROU") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 3 || r1 < 0) {
                uart_send_str("OUT: Invalid reg\n");
                PC++;
                continue;
            }
            int addr = atoi(words[2]);
            if (addr < 0 || addr >= RAM_SIZE) {
                uart_send_str("OUT: Invalid RAM address\n");
                break;
            }
            registers[r1] = RAM[addr];
            PC++;
            continue;
        }

                if (strcmp(words[0], "JIZ") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 3 || r1 < 0) {
                snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
                uart_send_str(msg_buf);
                PC++;
                continue;
            }
            if (registers[r1] == 0) {
                PC = (size_t)atoi(words[2]);
            } else {
                PC++;
            }
            continue;
        }

        if (strcmp(words[0], "JNZ") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 3 || r1 < 0) {
                snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
                uart_send_str(msg_buf);
                PC++;
                continue;
            }
            if (registers[r1] != 0) {
                PC = (size_t)atoi(words[2]);
            } else {
                PC++;
            }
            continue;
        }

        if (strcmp(words[0], "INP") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 2 || r1 < 0) {
                snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
                uart_send_str(msg_buf);
                PC++;
                continue;
            }
            uart_send_str("REQ_INP\n");
            char in_buf[16];
            memset(in_buf, 0, sizeof(in_buf));
            size_t in_idx = 0;
            uint8_t b;
            while (1) {
                if (uart_read_bytes(UART_PORT, &b, 1, pdMS_TO_TICKS(100)) > 0) {
                    if (b == '\n') {
                        in_buf[in_idx] = '\0';
                        registers[r1] = (uint16_t)atoi(in_buf);
                        break;
                    } else if (b != '\r' && in_idx < sizeof(in_buf) - 1) {
                        in_buf[in_idx++] = (char)b;
                    }
                }
            }
            PC++;
            continue;
        }

        if (strcmp(words[0], "CHR") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 2 || r1 < 0) {
                snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
                uart_send_str(msg_buf);
                PC++;
                continue;
            }
            snprintf(msg_buf, sizeof(msg_buf), "CHR: %u\n", (unsigned int)(registers[r1] & 0xFF));
            uart_send_str(msg_buf);
            PC++;
            continue;
        }

        if (strcmp(words[0], "KEY") == 0) {
            int r1 = parse_reg(words[1]);
            if (word_count < 2 || r1 < 0) {
                snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
                uart_send_str(msg_buf);
                PC++;
                continue;
            }
            uart_send_str("REQ_KEY\n");
            char k_buf[16];
            memset(k_buf, 0, sizeof(k_buf));
            size_t k_idx = 0;
            uint8_t b;
            while (1) {
                if (uart_read_bytes(UART_PORT, &b, 1, pdMS_TO_TICKS(100)) > 0) {
                    if (b == '\n') {
                        k_buf[k_idx] = '\0';
                        registers[r1] = (uint16_t)atoi(k_buf);
                        break;
                    } else if (b != '\r' && k_idx < sizeof(k_buf) - 1) {
                        k_buf[k_idx++] = (char)b;
                    }
                }
            }
            PC++;
            continue;
        }


        if (strcmp(words[0], "JMP") == 0) {
            if (word_count == 2) {
                PC = (size_t)atoi(words[1]);
                continue;
            } else if (word_count >= 3) {
                if (jumpcounter == 0) {
                    jumpnumber = atoi(words[2]);
                }
                if (jumpcounter < jumpnumber) {
                    jumpcounter++;
                    PC = (size_t)atoi(words[1]);
                    continue;
                } else {
                    jumpcounter = 0;
                    jumpnumber = 0;
                    PC++;
                    continue;
                }
            }
        }

        bool is_single = (strcmp(words[0], "LDI") == 0 || strcmp(words[0], "DIS") == 0);
        int needed = is_single ? 1 : 3;

        if (word_count < 1 + needed) {
            snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
            uart_send_str(msg_buf);
            PC++;
            continue;
        }

        int reg1 = parse_reg(words[1]);
        int reg2 = is_single ? 8 : parse_reg(words[2]);
        int reg3 = is_single ? 8 : parse_reg(words[3]);

        if (reg1 < 0 || (is_single == false && (reg2 < 0 || reg3 < 0))) {
            snprintf(msg_buf, sizeof(msg_buf), "OUT: Invalid reg at PC=%u\n", (unsigned int)PC);
            uart_send_str(msg_buf);
            PC++;
            continue;
        }

        uint16_t aval1 = registers[reg1];
        uint16_t aval2 = registers[reg2];

        if (strcmp(words[0], "LDI") == 0) {
            if (word_count >= 3) {
                registers[reg1] = (uint16_t)atoi(words[2]);
            }
        } else if (strcmp(words[0], "DIS") == 0) {
            snprintf(msg_buf, sizeof(msg_buf), "OUT: %u\n", registers[reg1]);
            uart_send_str(msg_buf);
        } else if (strcmp(words[0], "ADD") == 0) {
            registers[reg3] = (uint16_t)(aval1 + aval2);
        } else if (strcmp(words[0], "SUB") == 0) {
            registers[reg3] = (uint16_t)(aval1 - aval2);
        } else if (strcmp(words[0], "MUL") == 0) {
            registers[reg3] = (uint16_t)(aval1 * aval2);
        } else if (strcmp(words[0], "DIV") == 0) {
            if (aval2 == 0) {
                uart_send_str("OUT: cannot divide by zero\n");
                PC++;
                continue;
            }
            registers[reg3] = (uint16_t)(aval1 / aval2);
        }

        PC++;
    }

    if (video_dirty) {
        send_video_frame();
    }
    uart_send_str("HALTED\n");
}

typedef char InstructionLine[MAX_LEN];

extern "C" void app_main(void) {
    RAM = (uint16_t *)heap_caps_calloc(RAM_SIZE, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (RAM == NULL) {
        RAM = (uint16_t *)calloc(RAM_SIZE, sizeof(uint16_t));
    }

    instructions = (InstructionLine *)heap_caps_calloc(MAX_LINES, sizeof(InstructionLine), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (instructions == NULL) {
        instructions = (InstructionLine *)calloc(MAX_LINES, sizeof(InstructionLine));
    }

    init_uart();
    vTaskDelay(pdMS_TO_TICKS(1500));

    while (1) {
        receive_instructions_over_uart();
        run_cpu();
    }
}
