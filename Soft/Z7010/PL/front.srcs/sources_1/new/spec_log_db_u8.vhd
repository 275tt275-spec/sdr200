library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity spec_log_db_u8 is
    generic (
        -- Опорный уровень в целых дБ (подберите под N_avg и SCALE_SCH):
        -- например, 10*log10(5) ~= 7 дБ компенсирует накопление 5 кадров
        OFFSET_DB : integer := 7
    );
    port (
        aclk      : in  std_logic;
        aresetn   : in  std_logic;
        s_sum     : in  unsigned(35 downto 0);
        s_valid   : in  std_logic;
        s_tlast   : in  std_logic;
        m_axis_tdata  : out std_logic_vector(7 downto 0);
        m_axis_tkeep  : out std_logic_vector(0 downto 0);
        m_axis_tvalid : out std_logic;
        m_axis_tlast  : out std_logic;
        m_axis_tready : in  std_logic
    );
end spec_log_db_u8;

architecture rtl of spec_log_db_u8 is
    type lut16_t is array (0 to 15) of unsigned(9 downto 0);
    -- round(10 * log10(1 + (m + 0.5) / 16) * 256)
    constant FRAC_LUT : lut16_t := (
        to_unsigned( 34, 10), to_unsigned(100, 10), to_unsigned(163, 10), to_unsigned(225, 10),
        to_unsigned(284, 10), to_unsigned(342, 10), to_unsigned(398, 10), to_unsigned(452, 10),
        to_unsigned(505, 10), to_unsigned(556, 10), to_unsigned(606, 10), to_unsigned(655, 10),
        to_unsigned(702, 10), to_unsigned(748, 10), to_unsigned(793, 10), to_unsigned(837, 10)
    );
begin
    
    m_axis_tkeep <= "1";

    process(aclk)
        variable msb      : integer range 0 to 35;
        variable found    : boolean;
        variable shifted  : unsigned(35 downto 0);
        variable frac_idx : integer range 0 to 15;
        variable db_q8    : integer;
        variable db_int   : integer;
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                m_axis_tdata <= (others => '0');
                m_axis_tvalid <= '0';
                m_axis_tlast <= '0';
            else
                m_axis_tvalid <= s_valid;
                m_axis_tlast <= s_tlast;

                if s_valid = '1' then
                    if s_sum = 0 then
                        m_axis_tdata <= (others => '0');
                    else
                        msb   := 0;
                        found := false;
                        for i in 35 downto 0 loop
                            if not found and s_sum(i) = '1' then
                                msb   := i;
                                found := true;
                            end if;
                        end loop;

                        -- Ставим найденную старшую '1' в разряд 35; биты 34..31 = мантисса
                        shifted  := shift_left(s_sum, 35 - msb);
                        frac_idx := to_integer(shifted(34 downto 31));

                        -- +128 даёт честное округление к ближайшему 1 дБ
                        db_q8  := msb * 771 + to_integer(FRAC_LUT(frac_idx)) - OFFSET_DB * 256 + 128;
                        db_int := db_q8 / 256;

                        if db_int < 0 then
                            m_axis_tdata <= (others => '0');
                        elsif db_int > 255 then
                            m_axis_tdata <= (others => '1');
                        else
                            m_axis_tdata <= std_logic_vector(to_unsigned(db_int, 8));
                        end if;
                    end if;
                end if;
            end if;
        end if;
    end process;
end rtl;
