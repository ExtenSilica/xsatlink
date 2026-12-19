> Medições históricas do SoC anterior; os números atuais estão no README e na página da extensão.

# Xsatlink: resumo em português

Extensão RISC-V customizada com quatro instruções para sincronização de quadros de telemetria
de satélite. Ela procura o marcador de sincronismo (o ASM `1ACFFC1D` do CCSDS) num fluxo de
**decisões suaves de 2 bits**, avaliando as 4 hipóteses de fase da portadora QPSK com uma
única instrução. É feita para núcleos RV32 pequenos, sem unidade vetorial, que recebem
telemetria por enlaces fracos.

## Instruções

Todas são do tipo R, com opcode CUSTOM-0 e `funct7 = 0000001`.

| Instrução | funct3 | O que faz |
| --- | --- | --- |
| `xsat.qscore` | 000 | 16 símbolos QPSK com decisão suave em I e Q → 4 pontuações int8 (0°, 90°, 180°, 270°) |
| `xsat.bscore` | 001 | 32 bits BPSK com decisão suave → correlação ponderada com o marcador |
| `xsat.setm` | 010 | grava o marcador de 32 bits e devolve o anterior |
| `xsat.getm` | 011 | lê o marcador (valor de reset `0x1ACFFC1D`) |

`funct3 = 1xx` é reservado e gera instrução ilegal.

- **Formato dos operandos:** `{rs2, rs1}` guarda 32 decisões suaves, 2 bits cada: um bit de
  decisão dura e um bit de confiabilidade (forte ou fraca). Os níveis são ±1 e ±3.
- **Estado:** um único registrador de 32 bits, o marcador. Nenhum CSR novo.
- **Detalhe que importa:** das 4 pontuações, só 2 são independentes (180° = −0°, 270° = −90°).
  O hardware calcula duas correlações. As linhas de base em software também aproveitam isso,
  para a comparação ser justa.

## Resultados

- **Qualidade de detecção (simulação de Monte Carlo, `quality.md`):** com a mesma taxa de
  falso alarme (10⁻⁴ por posição), a decisão suave de 2 bits precisa de cerca de **0,8 dB a
  menos** de Es/N0 que a decisão dura para chegar a 80–90 % de detecção. Curiosamente,
  correlacionar as amostras sem quantizar fica *pior* que a decisão suave de 2 bits, porque a
  correlação simples não é a estatística ótima. O ótimo de Massey (1972) ainda fica uns 1,2 dB
  à frente.
- **Velocidade (NEORV32 completo em simulação, `benchmarks.md`):** na busca do marcador em 256
  posições, `xsat.qscore` gasta **129 ciclos por posição**. É o mesmo custo do laço com decisão
  dura usando `xor` + `cpop` (127), só que com a qualidade da decisão suave. É **2,1 vezes mais
  rápido** que o melhor software com decisão suave que escrevemos (Zbb, 273 ciclos), 4,5 vezes
  mais rápido que tabelas (579) e 14 vezes mais rápido que C simples (1854).
- **Custo em hardware (ECP5, `synthesis.md`):** dentro do NEORV32 completo, **+346 LUT4 e +231
  flip-flops**, sem BRAM e sem DSP. Em nenhuma das três rodadas de place-and-route ela virou o
  caminho crítico (78–81 MHz contra 81–83 MHz sem CFU). A unidade sozinha chega a cerca de
  89 MHz.

Em uma frase: **qualidade de decisão suave pelo custo de decisão dura**, justamente na
aquisição, quando o enlace está no pior momento.

## Hardware e software

- **`rtl/xsatlink_core.vhd`:** núcleo VHDL portátil, sem dependência de SoC nem de fabricante.
  A latência é de 3 ciclos, com um registrador de pipeline no meio da árvore de somas.
- **`rtl/neorv32/`:** adaptador para a CFU do NEORV32 e arquivos únicos prontos para substituir
  a CFU, um para a v1.13.8.2 em diante e outro (`legacy/`) para versões anteriores.
- **`sw/xsatlink.h`:** intrínsecos via `.insn`, que funcionam no GCC e no Clang sem modificação,
  um modelo em software idêntico ao hardware e funções para extrair janelas do fluxo.

## Verificação

- Modelo de referência em Python e uma sequência de 419 vetores com estado.
- Testbench VHDL no GHDL, que confere resultado, latência e as 6 codificações reservadas.
- Teste de mutação: um erro plantado no RTL precisa ser pego pelo testbench, e é.
- Firmware rodando no NEORV32 v1.13.8.2 completo em simulação: 852 verificações, 0 erros.

## Limites

- Tudo foi verificado em simulação. Não houve teste em placa.
- O estudo de qualidade supõe AGC ideal, sincronismo de símbolo ideal e só ruído AWGN.
- A ideia de correlação ponderada não é nova (Massey, 1972), nem a de sincronizadores CCSDS com
  decisão suave em FPGA. O que a Xsatlink acrescenta é a interface: uma instrução escalar RV32
  que pontua as 4 hipóteses de fase QPSK a partir de decisões suaves de 2 bits, com resultado
  bit a bit idêntico a um modelo publicado. Não encontramos essa interface específica, mas a
  busca não foi exaustiva.
- Ficam fora da versão 0.1.0: `xsat.hunt`, o desembaralhador CCSDS (`xsat.prbs.*`) e
  `xsat.crc16.w`.

Especificação completa (em inglês): [`spec.md`](spec.md).
