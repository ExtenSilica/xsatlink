/* GENERATED from opcodes.json - Xsatlink 0.1.0 encodings (CUSTOM-0, R-type, funct7 = 0000001) */
#ifndef XSATLINK_OPCODES_H
#define XSATLINK_OPCODES_H
#define XSAT_OPCODE_CUSTOM0 0x0Bu
#define XSAT_FUNCT7         0x01u
#define XSAT_FUNCT3_QSCORE  0x0u
#define XSAT_FUNCT3_BSCORE  0x1u
#define XSAT_FUNCT3_SETM    0x2u
#define XSAT_FUNCT3_GETM    0x3u
/* instruction word for rd, rs1, rs2 */
#define XSAT_INSN(f3, rd, rs1, rs2) \
  ((XSAT_FUNCT7 << 25) | ((rs2) << 20) | ((rs1) << 15) | ((f3) << 12) | ((rd) << 7) | XSAT_OPCODE_CUSTOM0)
#define XSAT_MARKER_RESET   0x1ACFFC1Du
#endif
