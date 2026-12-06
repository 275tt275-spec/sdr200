
library IEEE;
use IEEE.STD_LOGIC_1164.ALL;

-- Uncomment the following library declaration if using
-- arithmetic functions with Signed or Unsigned values
--use IEEE.NUMERIC_STD.ALL;

-- Uncomment the following library declaration if instantiating
-- any Xilinx leaf cells in this code.
--library UNISIM;
--use UNISIM.VComponents.all;

entity TXA is
    Port ( 
        s_axis_audio_tdata : in STD_LOGIC_VECTOR (23 downto 0);
        s_axis_audio_tvalid : in STD_LOGIC;
        s_adc_data_rx0 : in std_logic_vector(15 downto 0);
        s_adc_data_rx1 : in std_logic_vector(15 downto 0);
        DAC_DCI_N : out STD_LOGIC;
        DAC_DCI_P : out STD_LOGIC;
        DAC_DCO_P : in STD_LOGIC;
        DAC_DCO_N : in STD_LOGIC;
        DAC_D_N : out STD_LOGIC_VECTOR ( 15 downto 0 );
        DAC_D_P : out STD_LOGIC_VECTOR ( 15 downto 0 );
		cfg_addra : in STD_LOGIC_VECTOR (7 downto 0);
        cfg_dina : in STD_LOGIC_VECTOR (31 downto 0);
		cfg_douta : out STD_LOGIC_VECTOR (31 downto 0);
        cfg_wr : in STD_LOGIC;
        aresetn : in STD_LOGIC;
        aclk : in STD_LOGIC
    );
end TXA;

architecture Behavioral of TXA is
    
    component TXA_channel16 is
    Port ( 
        m_dac_tdata : out STD_LOGIC_VECTOR (15 downto 0);
        s_axis_audio_tdata : in STD_LOGIC_VECTOR (23 downto 0);
        s_axis_audio_tvalid : in STD_LOGIC;
        s_adc_data_rx0 : in std_logic_vector(15 downto 0);
        s_adc_data_rx1 : in std_logic_vector(15 downto 0);
        s_axis_cfg_tdata : in STD_LOGIC_VECTOR (31 downto 0);
        s_axis_cfg_tdest : in STD_LOGIC_VECTOR (7 downto 0);
        s_axis_cfg_tvalid : in STD_LOGIC;
        cfg_data_out : out STD_LOGIC_VECTOR (31 downto 0);
        aresetn : in std_logic;
        aclk : in std_logic
    );
    end component TXA_channel16;

    component dac_out is
    Port (
       aclk       : in  STD_LOGIC;
       aresetn    : in  STD_LOGIC;
       bist_mode  : in  STD_LOGIC; -- бит 0: режим BIST (нули)
       bist_start : in  STD_LOGIC; -- бит 1: фронт запуска 16-тактового пакета
       bist_cal   : in  STD_LOGIC; -- бит 2: непрерывный меандр 0x5555/0xAAAA для калибровки SEEK
       s_dac_in   : in  STD_LOGIC_VECTOR (15 downto 0);
       m_dout_p   : out STD_LOGIC_VECTOR (15 downto 0);
       m_dout_n   : out STD_LOGIC_VECTOR (15 downto 0);
       m_dci_p    : out STD_LOGIC;
       m_dci_n    : out STD_LOGIC;
       s_dco_p    : in  STD_LOGIC;
       s_dco_n    : in  STD_LOGIC
    );
    end component dac_out;
        
    signal dac_tdata     : STD_LOGIC_VECTOR (15 downto 0);
    signal bist_ctrl_reg : STD_LOGIC_VECTOR (2 downto 0) := "000";

begin

-- Дешифратор регистра 0x024F (FPGA_TXA_TEST) в домене aclk
process(aclk)
begin
    if rising_edge(aclk) then
        if aresetn = '0' then
            bist_ctrl_reg <= "000";
        elsif cfg_wr = '1' and cfg_addra = x"05" then
            bist_ctrl_reg <= cfg_dina(2 downto 0);
        end if;
    end if;
end process;
    
TXA_channel_0 : TXA_channel16
    port map ( 
        m_dac_tdata => dac_tdata,
        s_axis_audio_tdata => s_axis_audio_tdata,
        s_axis_audio_tvalid => s_axis_audio_tvalid,
        s_adc_data_rx0 => s_adc_data_rx0,
        s_adc_data_rx1 => s_adc_data_rx1,
        s_axis_cfg_tdata => cfg_dina,
        s_axis_cfg_tdest => cfg_addra(7 downto 0),
        s_axis_cfg_tvalid => cfg_wr,
        cfg_data_out => cfg_douta,
--        m_dds_tdata => dds_tdata,
        aresetn => aresetn,
        aclk => aclk
    );

dac_out_0 : dac_out
    port map (
       aclk       => aclk,
       aresetn    => aresetn,
       bist_mode  => bist_ctrl_reg(0),
       bist_start => bist_ctrl_reg(1),
       bist_cal   => bist_ctrl_reg(2),
       s_dac_in   => dac_tdata,
       m_dout_p   => DAC_D_P,
       m_dout_n   => DAC_D_N,
       m_dci_p    => DAC_DCI_P,
       m_dci_n    => DAC_DCI_N,
       s_dco_p    => DAC_DCO_P,
       s_dco_n    => DAC_DCO_N
    );

end Behavioral;
