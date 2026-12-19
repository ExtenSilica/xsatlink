# Measured programs

The C the ExtenSilica server measures. `xs_ref` is the software and `xs_acc` uses the
extension. Both write the same bytes, and the server compares them.

| File | Software side |
| --- | --- |
| `xs_second.c` | 8 KB of tables for the CCSDS marker, the fastest software we know. Each side needs its own binary |
| `xs_user.c` | no tables, any marker |

`manifest` describes the core of each side and `gen_input.py` writes the input. `xs.h`
comes from the server; on any other system, declare the two functions yourself.
