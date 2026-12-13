library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity fft_pwr_avg is
    generic (
        FFT_LEN : positive := 1024;
        N_AVG   : positive := 5 -- 5 = 20 мс, 12 = 48 мс
    );
    port (
        aclk          : in  std_logic;
        aresetn       : in  std_logic;

        -- Подключается к m_axis_data_* ядра xfft v9.1
        s_axis_tdata  : in  std_logic_vector(31 downto 0);
        s_axis_tvalid : in  std_logic;
        s_axis_tlast  : in  std_logic;
        s_axis_tready : out std_logic;

        -- На вход spec_log_db_u8
        m_sum         : out unsigned(35 downto 0);
        m_valid       : out std_logic;
        m_tlast       : out std_logic
    );
end fft_pwr_avg;

architecture rtl of fft_pwr_avg is
    type ram_t is array (0 to FFT_LEN - 1) of unsigned(35 downto 0);
    signal acc_ram     : ram_t := (others => (others => '0'));
    attribute ram_style : string;
    attribute ram_style of acc_ram : signal is "block";

    signal pwr_reg     : unsigned(32 downto 0) := (others => '0');
    signal s1_valid    : std_logic := '0';
    signal s1_last     : std_logic := '0';
    signal s1_addr     : unsigned(9 downto 0) := (others => '0');
    signal s1_avg_cnt  : integer range 0 to N_AVG - 1 := 0;

    signal in_bin_cnt  : unsigned(9 downto 0) := (others => '0');
    signal in_avg_cnt  : integer range 0 to N_AVG - 1 := 0;

    signal ram_dout    : unsigned(35 downto 0) := (others => '0');
    signal s2_pwr      : unsigned(32 downto 0) := (others => '0');
    signal s2_valid    : std_logic := '0';
    signal s2_last     : std_logic := '0';
    signal s2_addr     : unsigned(9 downto 0) := (others => '0');
    signal s2_avg_cnt  : integer range 0 to N_AVG - 1 := 0;

begin
    s_axis_tready <= '1';

    -- Стадия 1: расширение до 17 бит защищает (-32768)^2 от смены знака
    process(aclk)
        variable re_s : signed(16 downto 0);
        variable im_s : signed(16 downto 0);
        variable re2  : signed(33 downto 0);
        variable im2  : signed(33 downto 0);
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                pwr_reg    <= (others => '0');
                s1_valid   <= '0';
                s1_last    <= '0';
                s1_addr    <= (others => '0');
                s1_avg_cnt <= 0;
                in_bin_cnt <= (others => '0');
                in_avg_cnt <= 0;
            else
                s1_valid <= s_axis_tvalid;
                s1_last  <= s_axis_tlast;

                if s_axis_tvalid = '1' then
                    re_s := resize(signed(s_axis_tdata(15 downto 0)), 17);
                    im_s := resize(signed(s_axis_tdata(31 downto 16)), 17);
                    re2  := re_s * re_s;
                    im2  := im_s * im_s;

                    pwr_reg    <= unsigned(re2(32 downto 0)) + unsigned(im2(32 downto 0));
                    -- fftshift: инверсия старшего бита ставит DC в бин 512
                    s1_addr    <= (not in_bin_cnt(9)) & in_bin_cnt(8 downto 0);
                    s1_avg_cnt <= in_avg_cnt;

                    if s_axis_tlast = '1' or to_integer(in_bin_cnt) = FFT_LEN - 1 then
                        in_bin_cnt <= (others => '0');
                        if in_avg_cnt = N_AVG - 1 then
                            in_avg_cnt <= 0;
                        else
                            in_avg_cnt <= in_avg_cnt + 1;
                        end if;
                    else
                        in_bin_cnt <= in_bin_cnt + 1;
                    end if;
                end if;
            end if;
        end if;
    end process;

    -- Стадия 2: синхронное чтение BRAM (разные адреса на соседних тактах)
    process(aclk)
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                ram_dout   <= (others => '0');
                s2_pwr     <= (others => '0');
                s2_valid   <= '0';
                s2_last    <= '0';
                s2_addr    <= (others => '0');
                s2_avg_cnt <= 0;
            else
                s2_valid   <= s1_valid;
                s2_last    <= s1_last;
                s2_pwr     <= pwr_reg;
                s2_addr    <= s1_addr;
                s2_avg_cnt <= s1_avg_cnt;
                if s1_valid = '1' then
                    ram_dout <= acc_ram(to_integer(s1_addr));
                end if;
            end if;
        end if;
    end process;

    -- Стадия 3: сложение и запись обратно в BRAM
    process(aclk)
        variable acc_next : unsigned(35 downto 0);
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                m_sum   <= (others => '0');
                m_valid <= '0';
                m_tlast <= '0';
            else
                m_valid <= '0';
                m_tlast <= '0';

                if s2_valid = '1' then
                    if s2_avg_cnt = 0 then
                        acc_next := resize(s2_pwr, 36);
                    else
                        acc_next := ram_dout + resize(s2_pwr, 36);
                    end if;

                    if s2_avg_cnt = N_AVG - 1 then
                        acc_ram(to_integer(s2_addr)) <= (others => '0');
                        m_sum   <= acc_next;
                        m_valid <= '1';
                        m_tlast <= s2_last;
                    else
                        acc_ram(to_integer(s2_addr)) <= acc_next;
                    end if;
                end if;
            end if;
        end if;
    end process;

end rtl;
