library IEEE;
use IEEE.STD_LOGIC_1164.ALL;

library UNISIM;
use UNISIM.VComponents.all;

entity dac_out is
    Port ( aclk         : in  STD_LOGIC;
           aresetn      : in  STD_LOGIC;
           s_daci_tdata : in  STD_LOGIC_VECTOR (15 downto 0);
           s_dacq_tdata : in  STD_LOGIC_VECTOR (15 downto 0);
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
            s_axis_aclken  : in  STD_LOGIC;
            m_axis_aclken  : in  STD_LOGIC;
            s_axis_aclk    : in  STD_LOGIC;
            s_axis_tvalid  : in  STD_LOGIC;
            s_axis_tready  : out STD_LOGIC;
            s_axis_tdata   : in  STD_LOGIC_VECTOR ( 31 downto 0 );
            m_axis_aclk    : in  STD_LOGIC;
            m_axis_tvalid  : out STD_LOGIC;
            m_axis_tready  : in  STD_LOGIC;
            m_axis_tdata   : out STD_LOGIC_VECTOR ( 31 downto 0 )
        );
    END COMPONENT clock_converter_32_0;

    signal dci            : std_logic;
    signal dco, dco_clk   : std_logic;
    signal dac_resetn     : std_logic;
    signal m_tvalid       : std_logic;
    signal dout_i, dout_q : STD_LOGIC_VECTOR (15 downto 0);
    signal dout           : STD_LOGIC_VECTOR (15 downto 0);
    signal dint_in        : STD_LOGIC_VECTOR (31 downto 0);
    signal dint_out       : STD_LOGIC_VECTOR (31 downto 0);

    signal sync_reset_reg : std_logic_vector(1 downto 0) := "00";
    attribute ASYNC_REG : string;
    attribute ASYNC_REG of sync_reset_reg : signal is "TRUE";

begin

    dint_in <= s_daci_tdata & s_dacq_tdata;

    dout_i <= dint_out(31 downto 16) when m_tvalid = '1' else (others => '0');
    dout_q <= dint_out(15 downto 0)  when m_tvalid = '1' else (others => '0');

    clock_converter_0: clock_converter_32_0
        port map (
            m_axis_aclk    => dco_clk,
            m_axis_aresetn => dac_resetn,
            s_axis_aclken  => '1',
            m_axis_aclken  => '1',
            m_axis_tdata   => dint_out,
            m_axis_tready  => '1',
            m_axis_tvalid  => m_tvalid,
            s_axis_aclk    => aclk,
            s_axis_aresetn => aresetn,
            s_axis_tdata   => dint_in,
            s_axis_tready  => open,
            s_axis_tvalid  => '1'
        );

    -- Правильный синхронизатор сброса: асинхронный вход в сброс, синхронный выход
    process(dco_clk, aresetn)
    begin
        if aresetn = '0' then
            sync_reset_reg <= "00";
        elsif rising_edge(dco_clk) then
            sync_reset_reg(0) <= '1';
            sync_reset_reg(1) <= sync_reset_reg(0);
        end if;
    end process;

    dac_resetn <= sync_reset_reg(1);

    -- Дифференциальный входной буфер для такта DCO от AD9783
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

    -- Глобальный тактовый буфер (исключает проблемы при разводке пинов в разных регионах)
    dco_bufg : BUFG
        port map (
            O => dco_clk,
            I => dco
        );

    -- Генерация 16 дифференциальных линий данных DDR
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
                D1 => dout_i(k),
                D2 => dout_q(k),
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

    -- Генерация тактового сигнала данных (DCI) со сдвигом фазы (Center-Aligned)
    -- D1='0', D2='1' инвертирует DCI относительно данных, ставя фронты DCI ровно в центр окон I и Q
    dci_oddr : ODDR
        generic map(
            DDR_CLK_EDGE => "SAME_EDGE",
            INIT         => '0',
            SRTYPE       => "SYNC"
        )
        port map (
            Q  => dci,
            C  => dco_clk,
            CE => '1',
            D1 => '0',
            D2 => '1',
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
