library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

library UNISIM;
use UNISIM.VComponents.all;

entity zynq_lvds_rx is
    generic (
        FFT_LEN        : positive := 1024;
        LINE_PKT_WORDS : positive := 256;
--        FFT_CFG_WORD   : std_logic_vector(15 downto 0) := X"02AD"
        FFT_CFG_WORD   : std_logic_vector(15 downto 0) := X"0001"
    );
    port (
        lvds_clk_p           : in  std_logic;
        lvds_clk_n           : in  std_logic;
        lvds_data_p          : in  std_logic;
        lvds_data_n          : in  std_logic;

        aclk                 : in  std_logic;
        aresetn              : in  std_logic;

        -- [15:0] = I (signed), [31:16] = Q (signed)
        m_axis_tdata         : out std_logic_vector(31 downto 0);
        m_axis_tvalid        : out std_logic;
        m_axis_tlast         : out std_logic;
        m_axis_tready        : in  std_logic;

        m_axis_config_tdata  : out std_logic_vector(15 downto 0);
        m_axis_config_tvalid : out std_logic;
        m_axis_config_tlast  : out std_logic;
        m_axis_config_tready : in  std_logic
    );
end zynq_lvds_rx;

architecture Behavioral of zynq_lvds_rx is

    component decode
        port (
            datain   : in  std_logic_vector(9 downto 0);
            dispin   : in  std_logic;
            dataout  : out std_logic_vector(8 downto 0);
            dispout  : out std_logic;
            code_err : out std_logic;
            disp_err : out std_logic
        );
    end component;

    -- IP Catalog: Independent Clocks + First Word Fall Through (FWFT)
    component fifo_serin
        port (
            rst         : in  std_logic;
            wr_clk      : in  std_logic;
            rd_clk      : in  std_logic;
            din         : in  std_logic_vector(31 downto 0);
            wr_en       : in  std_logic;
            rd_en       : in  std_logic;
            dout        : out std_logic_vector(31 downto 0);
            full        : out std_logic;
            empty       : out std_logic;
            wr_rst_busy : out std_logic;
            rd_rst_busy : out std_logic
        );
    end component;

    signal clk_line_raw   : std_logic;
    signal clk_line       : std_logic;
    signal rx_data_bit    : std_logic;

    signal rst_sync_reg1  : std_logic := '1';
    signal rst_sync_reg2  : std_logic := '1';
    signal reset_line     : std_logic;

    signal shift_reg      : std_logic_vector(9 downto 0) := (others => '0');
    signal rx_data_10bit  : std_logic_vector(9 downto 0) := (others => '0');
    signal bit_count      : integer range 0 to 9 := 0;
    signal bitslip_timer  : integer range 0 to 15 := 0;

    signal dec_out_9bit   : std_logic_vector(8 downto 0);
    signal dec_data       : std_logic_vector(7 downto 0);
    signal dec_is_k       : std_logic;
    signal dec_err        : std_logic;
    signal dec_dispout    : std_logic;
    signal current_disp   : std_logic := '0';

    type rx_state_t is (ST_WAIT_COMMA, ST_RECEIVE_BYTES);
    signal state          : rx_state_t := ST_WAIT_COMMA;
    signal byte_pos       : integer range 0 to 3 := 0;
    signal sample_count   : integer range 0 to LINE_PKT_WORDS - 1 := 0;
    signal word_32bit     : std_logic_vector(31 downto 0) := (others => '0');

    signal fifo_wren      : std_logic := '0';
    signal fifo_din       : std_logic_vector(31 downto 0) := (others => '0');
    signal fifo_rden      : std_logic;
    signal fifo_dout      : std_logic_vector(31 downto 0);
    signal fifo_full      : std_logic;
    signal fifo_empty     : std_logic;
    signal wr_rst_busy    : std_logic;
    signal rd_rst_busy    : std_logic;

    signal axis_valid_i   : std_logic;
    signal axis_fire      : std_logic;
    signal fft_sample_cnt : unsigned(9 downto 0) := (others => '0');
    signal config_done    : std_logic := '0';

begin

    IBUFDS_clk_inst : IBUFDS
        generic map (IOSTANDARD => "LVDS_25", DIFF_TERM => TRUE)
        port map (O => clk_line_raw, I => lvds_clk_p, IB => lvds_clk_n);

    IBUFDS_data_inst : IBUFDS
        generic map (IOSTANDARD => "LVDS_25", DIFF_TERM => TRUE)
        port map (O => rx_data_bit, I => lvds_data_p, IB => lvds_data_n);

    clk_line <= not clk_line_raw;

    process(clk_line)
    begin
        if rising_edge(clk_line) then
            rst_sync_reg1 <= not aresetn;
            rst_sync_reg2 <= rst_sync_reg1;
        end if;
    end process;

    reset_line <= rst_sync_reg2;

    process(clk_line)
        variable next_word10 : std_logic_vector(9 downto 0);
    begin
        if rising_edge(clk_line) then
            if reset_line = '1' then
                shift_reg     <= (others => '0');
                rx_data_10bit <= (others => '0');
                bit_count     <= 0;
                bitslip_timer <= 0;
                current_disp  <= '0';
                state         <= ST_WAIT_COMMA;
                byte_pos      <= 0;
                sample_count  <= 0;
                word_32bit    <= (others => '0');
                fifo_wren     <= '0';
                fifo_din      <= (others => '0');
            else
                fifo_wren   <= '0';
                next_word10 := rx_data_bit & shift_reg(9 downto 1);
                shift_reg   <= next_word10;

                if bit_count = 9 then
                    rx_data_10bit <= next_word10;
                    current_disp  <= dec_dispout;

                    if bitslip_timer > 0 then
                        bitslip_timer <= bitslip_timer - 1;
                        bit_count     <= 0;
                    elsif dec_err = '1' then
                        bitslip_timer <= 15;
                        bit_count     <= 1;
                    else
                        bit_count     <= 0;
                    end if;

                    if dec_is_k = '1' and dec_data = X"BC" then
                        byte_pos <= 0;
                        if state = ST_RECEIVE_BYTES then
                            state <= ST_WAIT_COMMA;
                        end if;
                    elsif state = ST_WAIT_COMMA then
                        if dec_is_k = '0' then
                            state                  <= ST_RECEIVE_BYTES;
                            sample_count           <= 0;
                            word_32bit(7 downto 0) <= dec_data;
                            byte_pos               <= 1;
                        end if;
                    elsif dec_is_k = '1' then
                        state <= ST_WAIT_COMMA;
                    elsif byte_pos = 0 then
                        word_32bit(7 downto 0) <= dec_data;
                        byte_pos               <= 1;
                    elsif byte_pos = 1 then
                        word_32bit(15 downto 8) <= dec_data;
                        byte_pos                <= 2;
                    elsif byte_pos = 2 then
                        word_32bit(23 downto 16) <= dec_data;
                        byte_pos                 <= 3;
                    else
                        fifo_din <= dec_data & word_32bit(23 downto 0);
                        if wr_rst_busy = '0' and fifo_full = '0' then
                            fifo_wren <= '1';
                        end if;
                        byte_pos <= 0;

                        if sample_count = LINE_PKT_WORDS - 1 then
                            state <= ST_WAIT_COMMA;
                        else
                            sample_count <= sample_count + 1;
                        end if;
                    end if;
                else
                    bit_count <= bit_count + 1;
                end if;
            end if;
        end if;
    end process;

    dec_data <= dec_out_9bit(7 downto 0);
    dec_is_k <= dec_out_9bit(8);

    u_decoder : decode
        port map (
            datain   => rx_data_10bit,
            dispin   => current_disp,
            dataout  => dec_out_9bit,
            dispout  => dec_dispout,
            code_err => dec_err,
            disp_err => open
        );

    async_fifo_inst : fifo_serin
        port map (
            rst         => reset_line,
            wr_clk      => clk_line,
            rd_clk      => aclk,
            din         => fifo_din,
            wr_en       => fifo_wren,
            rd_en       => fifo_rden,
            dout        => fifo_dout,
            full        => fifo_full,
            empty       => fifo_empty,
            wr_rst_busy => wr_rst_busy,
            rd_rst_busy => rd_rst_busy
        );

    axis_valid_i  <= (not fifo_empty) and (not rd_rst_busy);
    axis_fire     <= axis_valid_i and m_axis_tready;
    fifo_rden     <= axis_fire;

    m_axis_tdata <= fifo_dout(15 downto 0) & fifo_dout(31 downto 16);
--    m_axis_tdata  <= fifo_dout;
    m_axis_tvalid <= axis_valid_i;
    m_axis_tlast  <= '1' when to_integer(fft_sample_cnt) = FFT_LEN - 1 else '0';

    process(aclk)
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                fft_sample_cnt <= (others => '0');
            elsif axis_fire = '1' then
                if to_integer(fft_sample_cnt) = FFT_LEN - 1 then
                    fft_sample_cnt <= (others => '0');
                else
                    fft_sample_cnt <= fft_sample_cnt + 1;
                end if;
            end if;
        end if;
    end process;

    m_axis_config_tlast <= '1';

    process(aclk)
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                config_done          <= '0';
                m_axis_config_tvalid <= '0';
                m_axis_config_tdata  <= (others => '0');
            elsif config_done = '0' then
                m_axis_config_tvalid <= '1';
                m_axis_config_tdata  <= FFT_CFG_WORD;
                if m_axis_config_tready = '1' then
                    m_axis_config_tvalid <= '0';
                    config_done          <= '1';
                end if;
            end if;
        end if;
    end process;

end Behavioral;
