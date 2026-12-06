library IEEE;
use IEEE.STD_LOGIC_1164.ALL;

library UNISIM;
use UNISIM.VComponents.all;

entity dac_out is
    Port ( aclk         : in  STD_LOGIC;
           aresetn      : in  STD_LOGIC;
           bist_mode  : in  STD_LOGIC; -- бит 0: режим BIST (нули)
           bist_start : in  STD_LOGIC; -- бит 1: фронт запуска 16-тактового пакета
           bist_cal   : in  STD_LOGIC; -- бит 2: непрерывный меандр 0x5555/0xAAAA дл€ калибровки SEEK
           s_dac_in     : in  STD_LOGIC_VECTOR (15 downto 0);
           m_dout_p     : out STD_LOGIC_VECTOR (15 downto 0);
           m_dout_n     : out STD_LOGIC_VECTOR (15 downto 0);
           m_dci_p      : out STD_LOGIC;
           m_dci_n      : out STD_LOGIC;
           s_dco_p      : in  STD_LOGIC;
           s_dco_n      : in  STD_LOGIC
           );
end dac_out;

architecture Behavioral of dac_out is

    COMPONENT clock_converter_32_0 is
        Port (
            s_axis_aresetn : in  STD_LOGIC;
            m_axis_aresetn : in  STD_LOGIC;
            s_axis_aclk    : in  STD_LOGIC;
            s_axis_tvalid  : in  STD_LOGIC;
            s_axis_tready  : out STD_LOGIC;
            s_axis_tdata   : in  STD_LOGIC_VECTOR ( 15 downto 0 );
            m_axis_aclk    : in  STD_LOGIC;
            m_axis_tvalid  : out STD_LOGIC;
            m_axis_tready  : in  STD_LOGIC;
            m_axis_tdata   : out STD_LOGIC_VECTOR ( 15 downto 0 )
        );
    END COMPONENT clock_converter_32_0;

    signal dci               : std_logic;
    signal dco               : std_logic;
    signal pll_fb            : std_logic;
    signal clk_0_unbuf       : std_logic;
    signal clk_90_unbuf      : std_logic;
    signal dco_clk           : std_logic; -- ‘аза 0 град (данные)
    signal dco_clk_90        : std_logic; -- ‘аза +90 град (DCI)

    signal dac_resetn        : std_logic;
    signal dout              : STD_LOGIC_VECTOR (15 downto 0);
    signal dac_out           : STD_LOGIC_VECTOR (15 downto 0);
    signal tx_data           : STD_LOGIC_VECTOR (15 downto 0);

    signal bist_mode_sync  : std_logic_vector(1 downto 0) := "00";
    signal bist_start_sync : std_logic_vector(2 downto 0) := "000";
    signal bist_cal_sync   : std_logic_vector(1 downto 0) := "00";
    signal bist_active     : std_logic := '0';
    signal bist_cnt        : integer range 0 to 15 := 0;
    signal bist_pattern    : std_logic_vector(15 downto 0) := (others => '0');
    signal cal_toggle      : std_logic := '0';

    attribute ASYNC_REG    : string;
    attribute ASYNC_REG of bist_mode_sync  : signal is "TRUE";
    attribute ASYNC_REG of bist_start_sync : signal is "TRUE";
    attribute ASYNC_REG of bist_cal_sync   : signal is "TRUE";

begin

    data_inst : clock_converter_32_0
        Port map(
            s_axis_aresetn => aresetn,
            m_axis_aresetn => dac_resetn,
            s_axis_aclk    => aclk,
            s_axis_tvalid  => '1',
            s_axis_tready  => open,
            s_axis_tdata   => s_dac_in,
            m_axis_aclk    => dco_clk,
            m_axis_tvalid  => open,
            m_axis_tready  => '1',
            m_axis_tdata   => dac_out
        );

    -- –егистр дл€ синхронизации сброса в выходной тактовый домен (как в исходном коде)
    FDRE_inst : FDRE
        generic map (
            INIT => '1'
        )
        port map (
            Q  => dac_resetn,
            C  => dco_clk,
            CE => '1',
            R  => '0',
            D  => aresetn
        );

    -- ƒифференциальный входной буфер дл€ такта DCO от AD9783
    dco_ibufds : IBUFDS
        generic map (
            DIFF_TERM    => TRUE,
            IBUF_LOW_PWR => FALSE,
            IOSTANDARD   => "DEFAULT"
        )
        port map (
            O  => dco,
            I  => s_dco_p,
            IB => s_dco_n
        );

    -- PLL дл€ формировани€ тактов 0 град (данные) и +90 град (DCI)
    dac_pll_inst : PLLE2_BASE
        generic map (
            BANDWIDTH          => "OPTIMIZED",
            CLKFBOUT_MULT      => 8,        -- ƒл€ 122.88 ћ√ц (VCO = 983.04 ћ√ц)
            CLKFBOUT_PHASE     => 0.0,
            CLKIN1_PERIOD      => 8.138,    -- ѕериод 122.88 ћ√ц (дл€ 245.76 ћ√ц: 4.069 и MULT => 4)
            CLKOUT0_DIVIDE     => 8,
            CLKOUT1_DIVIDE     => 8,
            CLKOUT0_DUTY_CYCLE => 0.5,
            CLKOUT1_DUTY_CYCLE => 0.5,
            CLKOUT0_PHASE      => 0.0,
            CLKOUT1_PHASE      => 90.0,
            DIVCLK_DIVIDE      => 1,
            REF_JITTER1        => 0.010,
            STARTUP_WAIT       => "FALSE"
        )
        port map (
            CLKOUT0  => clk_0_unbuf,
            CLKOUT1  => clk_90_unbuf,
            CLKOUT2  => open,
            CLKOUT3  => open,
            CLKOUT4  => open,
            CLKOUT5  => open,
            CLKFBOUT => pll_fb,
            LOCKED   => open,
            CLKIN1   => dco,
            PWRDWN   => '0',
            RST      => '0',
            CLKFBIN  => pll_fb
        );

    -- √лобальные тактовые буферы
    dco_bufg : BUFG
        port map (
            O => dco_clk,
            I => clk_0_unbuf
        );

    dco_90_bufg : BUFG
        port map (
            O => dco_clk_90,
            I => clk_90_unbuf
        );

   -- —инхронизаци€ управл€ющих сигналов BIST в домен dco_clk
    process(dco_clk)
    begin
        if rising_edge(dco_clk) then
            bist_mode_sync  <= bist_mode_sync(0) & bist_mode;
            bist_start_sync <= bist_start_sync(1 downto 0) & bist_start;
            bist_cal_sync   <= bist_cal_sync(0) & bist_cal;
        end if;
    end process;

    -- √енератор тестового пакета и калибровочного меандра
    process(dco_clk)
    begin
        if rising_edge(dco_clk) then
            if dac_resetn = '0' then
                bist_active  <= '0';
                bist_cnt     <= 0;
                bist_pattern <= (others => '0');
                cal_toggle   <= '0';
            else
                cal_toggle <= not cal_toggle;

                if bist_cal_sync(1) = '1' then
                    -- –ежим калибровки SEEK: непрерывный меандр 0x5555 / 0xAAAA
                    bist_active <= '0';
                    if cal_toggle = '0' then
                        bist_pattern <= x"5555";
                    else
                        bist_pattern <= x"AAAA";
                    end if;
                elsif bist_start_sync(2 downto 1) = "01" and bist_active = '0' then
                    -- –ежим BIST: 16-тактовый пакет "бегуща€ единица"
                    bist_active  <= '1';
                    bist_cnt     <= 0;
                    bist_pattern <= x"0001";
                elsif bist_active = '1' then
                    if bist_cnt = 15 then
                        bist_active  <= '0';
                        bist_pattern <= (others => '0');
                    else
                        bist_cnt     <= bist_cnt + 1;
                        bist_pattern <= bist_pattern(14 downto 0) & '0';
                    end if;
                else
                    bist_pattern <= (others => '0');
                end if;
            end if;
        end if;
    end process;

    tx_data <= bist_pattern when bist_mode_sync(1) = '1' else dac_out;

    -- √енераци€ 16 дифференциальных линий данных DDR (0 град)
    data_gen : for k in 0 to 15 generate
    begin
        data_oddr : ODDR
            generic map(
                DDR_CLK_EDGE => "SAME_EDGE",
                INIT         => '0',
                SRTYPE       => "SYNC"
            )
            port map (
                Q  => dout(k),
                C  => dco_clk,
                CE => '1',
                D1 => tx_data(k),
                D2 => tx_data(k),
                R  => '0',
                S  => '0'
            );

        data_obufds : OBUFDS
            generic map (
                IOSTANDARD => "DEFAULT",
                SLEW       => "FAST"
            )
            port map (
                O  => m_dout_p(k),
                OB => m_dout_n(k),
                I  => dout(k)
            );
    end generate;

    -- √енераци€ тактового сигнала данных (DCI) со сдвигом +90 град
    dci_oddr : ODDR
        generic map(
            DDR_CLK_EDGE => "SAME_EDGE",
            INIT         => '0',
            SRTYPE       => "SYNC"
        )
        port map (
            Q  => dci,
            C  => dco_clk_90,
            CE => '1',
            D1 => '1',
            D2 => '0',
            R  => '0',
            S  => '0'
        );

    dci_obufds : OBUFDS
        generic map (
            IOSTANDARD => "DEFAULT",
            SLEW       => "FAST"
        )
        port map (
            O  => m_dci_p,
            OB => m_dci_n,
            I  => dci
        );

end Behavioral;
