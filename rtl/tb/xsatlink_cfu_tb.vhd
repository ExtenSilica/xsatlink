-- Xsatlink unit testbench: drives the NEORV32 drop-in (adapter + core) with the golden
-- vectors (tests/gen_vectors.py), checks every result, the 2-cycle latency, and that
-- reserved encodings never complete. Copyright 2026 ExtenSilica. SPDX: Apache-2.0
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.xsatlink_vectors_pkg.all;

entity xsatlink_cfu_tb is
end entity;

architecture tb of xsatlink_cfu_tb is
  signal clk    : std_ulogic := '0';
  signal rstn   : std_ulogic := '0';
  signal start  : std_ulogic := '0';
  signal inst   : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs1    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs2    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal rs3    : std_ulogic_vector(31 downto 0) := (others => '0');
  signal result : std_ulogic_vector(31 downto 0);
  signal valid  : std_ulogic;
  signal done   : boolean := false;

  function insn(f7 : std_ulogic_vector(6 downto 0); f3 : std_ulogic_vector(2 downto 0);
                opc : std_ulogic_vector(6 downto 0)) return std_ulogic_vector is
  begin  -- rd = x10, rs1 = x11, rs2 = x12
    return f7 & "01100" & "01011" & f3 & "01010" & opc;
  end function;
begin
  clk <= not clk after 5 ns when not done;

  dut: entity work.neorv32_cpu_alu_cfu
  port map (clk_i => clk, rstn_i => rstn, start_i => start, inst_i => inst,
            rs1_i => rs1, rs2_i => rs2, rs3_i => rs3, result_o => result, valid_o => valid);

  stim: process
    variable errors, lat : natural := 0;
    procedure issue(i : std_ulogic_vector(31 downto 0); a, b : std_ulogic_vector(31 downto 0)) is
    begin
      inst <= i; rs1 <= a; rs2 <= b; start <= '1';
      wait until rising_edge(clk);
      start <= '0';
      wait for 1 ns;                          -- observe the values registered at this edge
    end procedure;
    procedure tick is
    begin
      wait until rising_edge(clk);
      wait for 1 ns;
    end procedure;
  begin
    rstn <= '0';
    wait for 23 ns;
    rstn <= '1';
    wait until rising_edge(clk);

    for n in VECTORS'range loop
      issue(insn("0000001", VECTORS(n).op, "0001011"), VECTORS(n).rs1, VECTORS(n).rs2);
      lat := 1;
      while valid /= '1' loop
        tick;
        lat := lat + 1;
        assert lat < 10 report "timeout on vector " & integer'image(n) severity failure;
      end loop;
      if lat /= 3 then
        report "vector " & integer'image(n) & ": latency " & integer'image(lat) severity error;
        errors := errors + 1;
      end if;
      if result /= VECTORS(n).rd then
        report "vector " & integer'image(n) & ": got " & to_hstring(result) &
               " expected " & to_hstring(VECTORS(n).rd) severity error;
        errors := errors + 1;
      end if;
      tick;
      assert valid = '0' report "valid held for more than one cycle" severity error;
    end loop;

    -- reserved encodings: funct3 = 1xx, other funct7, CUSTOM-1 -> must never complete
    for k in 0 to 5 loop
      case k is
        when 0 => issue(insn("0000001", "100", "0001011"), x"00000000", x"00000000");
        when 1 => issue(insn("0000001", "111", "0001011"), x"00000000", x"00000000");
        when 2 => issue(insn("0000000", "000", "0001011"), x"00000000", x"00000000");
        when 3 => issue(insn("1000001", "001", "0001011"), x"00000000", x"00000000");
        when 4 => issue(insn("0000001", "000", "0101011"), x"00000000", x"00000000");
        when others => issue(insn("0000001", "010", "0101011"), x"FFFFFFFF", x"00000000");  -- must not write M
      end case;
      for c in 1 to 20 loop
        if valid = '1' then
          report "reserved encoding " & integer'image(k) & " completed" severity error;
          errors := errors + 1;
        end if;
        tick;
      end loop;
    end loop;
    -- the marker must be untouched by the reserved setm attempt above
    issue(insn("0000001", "011", "0001011"), x"00000000", x"00000000");
    while valid /= '1' loop tick; end loop;
    if result /= x"1ACFFC1D" then
      report "marker modified by a reserved encoding: " & to_hstring(result) severity error;
      errors := errors + 1;
    end if;

    if errors = 0 then
      report "XSATLINK TB PASS: " & integer'image(VECTORS'length) & " vectors, latency 3, 6 reserved encodings rejected" severity note;
    else
      report "XSATLINK TB FAIL: " & integer'image(errors) & " errors" severity failure;
    end if;
    done <= true;
    wait;
  end process;
end architecture;
