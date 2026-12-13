-- ================================================================================ --
-- Xsatlink core - soft-decision frame-sync scoring for RISC-V (portable, no SoC deps) --
-- -------------------------------------------------------------------------------- --
-- Specification: docs/spec.md. Golden model: tests/xsatlink_ref.py.                --
--                                                                                  --
-- op (funct3):  000 qscore  rd = {-S1, -S0, S1, S0} (int8 each, S0 in rd[7:0])     --
--               001 bscore  rd = S0 sign-extended                                  --
--               010 setm    rd = M (old), M <= rs1                                 --
--               011 getm    rd = M                                                 --
-- Operands: {rs2, rs1} = 32 soft bits, soft bit k at bits [2k+1:2k],               --
--           bit 1 = hard decision d, bit 0 = reliability r, level (1-2d)(1+2r).    --
-- Marker M (reset 0x1ACFFC1D, CCSDS ASM), bit k of the stream = M(31-k).           --
-- S0 = sum_k c_k L_k ; S1 = sum_j (cI_j * Q_j - cQ_j * I_j)  (90 deg hypothesis)    --
-- Timing: start_i is a single-cycle pulse; valid_o is high for one cycle three     --
-- clock cycles later (operand latch, half adder tree, rest of the tree + result),  --
-- with result_o stable while valid_o = '1'. Only op(2) = '0' is                    --
-- legal: the integration wrapper must not start the core for other values.        --
--                                                                                  --
-- Copyright 2026 ExtenSilica. SPDX-License-Identifier: Apache-2.0                  --
-- ================================================================================ --

library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity xsatlink_core is
  generic (
    MARKER_RESET : std_ulogic_vector(31 downto 0) := x"1ACFFC1D"
  );
  port (
    clk_i    : in  std_ulogic;
    rstn_i   : in  std_ulogic;                      -- async, low-active
    start_i  : in  std_ulogic;                      -- one-cycle pulse, legal op only
    op_i     : in  std_ulogic_vector(2 downto 0);   -- funct3
    rs1_i    : in  std_ulogic_vector(31 downto 0);
    rs2_i    : in  std_ulogic_vector(31 downto 0);
    result_o : out std_ulogic_vector(31 downto 0);
    valid_o  : out std_ulogic
  );
end entity;

architecture xsatlink_core_rtl of xsatlink_core is

  constant OP_QSCORE : std_ulogic_vector(1 downto 0) := "00";
  constant OP_BSCORE : std_ulogic_vector(1 downto 0) := "01";
  constant OP_SETM   : std_ulogic_vector(1 downto 0) := "10";

  signal marker  : std_ulogic_vector(31 downto 0);
  signal opa     : std_ulogic_vector(63 downto 0);  -- {rs2, rs1}, latched at start
  signal op      : std_ulogic_vector(1 downto 0);
  signal stage1  : std_ulogic;                     -- operands latched
  signal stage2  : std_ulogic;                     -- half trees registered
  signal done    : std_ulogic;
  signal h0, h1  : std_ulogic_vector(31 downto 0); -- registered half-tree sums (8 x 4 bit each)
  signal p0, p1  : std_ulogic_vector(31 downto 0); -- combinational half-tree sums
  signal res     : std_ulogic_vector(31 downto 0);
  signal s0, s1  : signed(7 downto 0);              -- -96..96

  -- Each term L = (1 - 2e)(1 + 2r) in {-3, -1, 1, 3} is written as 2u - 3 with the 2-bit
  -- unsigned code u = (not e, e xor r): (e, r) = (1, 1) -> 0, (1, 0) -> 1, (0, 0) -> 2, (0, 1) -> 3.
  -- So S = 2 * sum(u) - 96 over 32 terms, and sum(u) (0..96) is a balanced tree of narrow
  -- unsigned adders instead of a chain of signed ones.
  type u2_vec_t is array (0 to 31) of unsigned(1 downto 0);

  function code(e : std_ulogic; r : std_ulogic) return unsigned is
    variable u : unsigned(1 downto 0);
  begin
    u(1) := not e;
    u(0) := e xor r;
    return u;
  end function;

  -- pipeline split: first half of the tree (32 x 2 bit -> 8 x 4 bit) before the register,
  -- second half (8 x 4 bit -> 7 bit) after it
  type p4_vec_t is array (0 to 7) of unsigned(3 downto 0);

  function tree_lo(v : u2_vec_t) return p4_vec_t is
    type l1_t is array (0 to 15) of unsigned(2 downto 0);
    variable l1 : l1_t; variable l2 : p4_vec_t;
  begin
    for i in 0 to 15 loop l1(i) := resize(v(2*i), 3) + resize(v(2*i+1), 3); end loop;
    for i in 0 to 7  loop l2(i) := resize(l1(2*i), 4) + resize(l1(2*i+1), 4); end loop;
    return l2;
  end function;

  function tree_hi(l2 : p4_vec_t) return unsigned is
    type l3_t is array (0 to 3) of unsigned(4 downto 0);
    type l4_t is array (0 to 1) of unsigned(5 downto 0);
    variable l3 : l3_t; variable l4 : l4_t;
  begin
    for i in 0 to 3 loop l3(i) := resize(l2(2*i), 5) + resize(l2(2*i+1), 5); end loop;
    for i in 0 to 1 loop l4(i) := resize(l3(2*i), 6) + resize(l3(2*i+1), 6); end loop;
    return resize(l4(0), 7) + resize(l4(1), 7);
  end function;

  function to_score(sum_u : unsigned(6 downto 0)) return signed is   -- 2 * sum - 96
  begin
    return signed(sum_u & '0') - to_signed(96, 8);
  end function;

begin

  -- correlations (combinational on the latched operands) ---------------------------------
  half_trees: process(opa, marker)
    variable u0, u1 : u2_vec_t;
    variable q0, q1 : p4_vec_t;
    variable dI, rI, dQ, rQ, mI, mQ : std_ulogic;
  begin
    for j in 0 to 15 loop
      dI := opa(4*j + 1); rI := opa(4*j);       -- soft bit 2j   (I)
      dQ := opa(4*j + 3); rQ := opa(4*j + 2);   -- soft bit 2j+1 (Q)
      mI := marker(31 - 2*j);                   -- marker bit 2j
      mQ := marker(30 - 2*j);                   -- marker bit 2j+1
      -- 0 deg: cI*I + cQ*Q
      u0(2*j)     := code(dI xor mI, rI);
      u0(2*j + 1) := code(dQ xor mQ, rQ);
      -- 90 deg: cI*Q - cQ*I   (the minus sign flips e)
      u1(2*j)     := code(dQ xor mI, rQ);
      u1(2*j + 1) := code(not (dI xor mQ), rI);
    end loop;
    q0 := tree_lo(u0);
    q1 := tree_lo(u1);
    for i in 0 to 7 loop
      p0(4*i + 3 downto 4*i) <= std_ulogic_vector(q0(i));
      p1(4*i + 3 downto 4*i) <= std_ulogic_vector(q1(i));
    end loop;
  end process;

  full_scores: process(h0, h1)
    variable q0, q1 : p4_vec_t;
  begin
    for i in 0 to 7 loop
      q0(i) := unsigned(h0(4*i + 3 downto 4*i));
      q1(i) := unsigned(h1(4*i + 3 downto 4*i));
    end loop;
    s0 <= to_score(tree_hi(q0));
    s1 <= to_score(tree_hi(q1));
  end process;

  -- control, marker register, result register --------------------------------------------
  seq: process(clk_i, rstn_i)
  begin
    if rstn_i = '0' then
      marker <= MARKER_RESET;
      opa    <= (others => '0');
      op     <= (others => '0');
      stage1 <= '0';
      stage2 <= '0';
      done   <= '0';
      h0     <= (others => '0');
      h1     <= (others => '0');
      res    <= (others => '0');
    elsif rising_edge(clk_i) then
      stage1 <= '0';
      stage2 <= '0';
      done   <= '0';
      if start_i = '1' then                        -- cycle 1: latch operands
        opa    <= rs2_i & rs1_i;
        op     <= op_i(1 downto 0);
        stage1 <= '1';
      end if;
      if stage1 = '1' then                         -- cycle 2: first half of both adder trees
        h0     <= p0;
        h1     <= p1;
        stage2 <= '1';
      end if;
      if stage2 = '1' then                         -- cycle 3: rest of the trees, result
        case op is
          when OP_QSCORE => res <= std_ulogic_vector(-s1) & std_ulogic_vector(-s0) &
                                   std_ulogic_vector(s1) & std_ulogic_vector(s0);
          when OP_BSCORE => res <= std_ulogic_vector(resize(s0, 32));
          when others    => res <= marker;         -- setm returns the old marker, getm the current
        end case;
        if op = OP_SETM then
          marker <= opa(31 downto 0);
        end if;
        done <= '1';
      end if;
    end if;
  end process;

  result_o <= res;
  valid_o  <= done;

end architecture;
