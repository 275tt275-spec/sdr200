library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
library xpm;
use xpm.vcomponents.all;

entity Zedboard_AXI_VGA is
    port (
        -- VGA Interface
        vga_clk     : in  std_logic;
        h_sync      : out std_logic;
        v_sync      : out std_logic;
        lcd_dclk    : out std_logic;
        lcd_de      : out std_logic;
        lcd_dctrl   : out std_logic;
        r           : out std_logic_vector(7 downto 0);
        g           : out std_logic_vector(7 downto 0);
        b           : out std_logic_vector(7 downto 0);
        frm_cpt_irq : out std_logic;

        -- AXI Control Interface
        s_axi_aclk     : in  std_logic;
        s_axi_aresetn  : in  std_logic;
        s_axi_awvalid  : in  std_logic;
        s_axi_awaddr   : in  std_logic_vector(31 downto 0);
        s_axi_awready  : out std_logic;
        s_axi_wvalid   : in  std_logic;
        s_axi_wdata    : in  std_logic_vector(31 downto 0);
        s_axi_wstrb    : in  std_logic_vector(3 downto 0);
        s_axi_wready   : out std_logic;
        s_axi_bvalid   : out std_logic;
        s_axi_bresp    : out std_logic_vector(1 downto 0);
        s_axi_bready   : in  std_logic;
        s_axi_arvalid  : in  std_logic;
        s_axi_araddr   : in  std_logic_vector(31 downto 0);
        s_axi_arready  : out std_logic;
        s_axi_rvalid   : out std_logic;
        s_axi_rdata    : out std_logic_vector(31 downto 0);
        s_axi_rresp    : out std_logic_vector(1 downto 0);
        s_axi_rready   : in  std_logic;

        -- AXI Master DMA Interface
        m_axi_aclk     : in  std_logic;
        m_axi_aresetn  : in  std_logic;
        m_axi_arready  : in  std_logic;
        m_axi_rdata    : in  std_logic_vector(31 downto 0);
        m_axi_rlast    : in  std_logic;
        m_axi_rvalid   : in  std_logic;
        m_axi_araddr   : out std_logic_vector(31 downto 0);
        m_axi_arlen    : out std_logic_vector(7 downto 0);
        m_axi_arsize   : out std_logic_vector(2 downto 0);
        m_axi_arburst  : out std_logic_vector(1 downto 0);
        m_axi_arprot   : out std_logic_vector(2 downto 0);
        m_axi_arvalid  : out std_logic;
        m_axi_rready   : out std_logic
    );
end entity Zedboard_AXI_VGA;

architecture rtl of Zedboard_AXI_VGA is

    attribute X_INTERFACE_INFO : string;
    attribute X_INTERFACE_PARAMETER : string;
    
    attribute X_INTERFACE_INFO of s_axi_aclk: signal is "xilinx.com:signal:clock:1.0 s_axi_aclk CLK";
    attribute X_INTERFACE_PARAMETER of s_axi_aclk: signal is "ASSOCIATED_BUSIF s_axi, ASSOCIATED_RESET s_axi_aresetn";
    attribute X_INTERFACE_INFO of s_axi_aresetn: signal is "xilinx.com:signal:reset:1.0 s_axi_aresetn RST";
    attribute X_INTERFACE_PARAMETER of s_axi_aresetn: signal is "POLARITY ACTIVE_LOW";

    attribute X_INTERFACE_INFO of m_axi_aclk: signal is "xilinx.com:signal:clock:1.0 m_axi_aclk CLK";
    attribute X_INTERFACE_PARAMETER of m_axi_aclk: signal is "ASSOCIATED_BUSIF m_axi, ASSOCIATED_RESET m_axi_aresetn";
    attribute X_INTERFACE_INFO of m_axi_aresetn: signal is "xilinx.com:signal:reset:1.0 m_axi_aresetn RST";
    attribute X_INTERFACE_PARAMETER of m_axi_aresetn: signal is "POLARITY ACTIVE_LOW";

    -- Состояния DMA
    constant IDLE        : std_logic_vector(7 downto 0) := x"01";
    constant ADDR_READY  : std_logic_vector(7 downto 0) := x"02";
    constant READ        : std_logic_vector(7 downto 0) := x"04";
    constant READ_REQ    : std_logic_vector(7 downto 0) := x"08";
    constant WAIT_VSYNC  : std_logic_vector(7 downto 0) := x"10";

    -- VGA-регистры
    signal h_sync_r      : std_logic := '0';
    signal h_cnt         : unsigned(10 downto 0) := (others => '0');
    signal v_sync_r      : std_logic := '0';
    signal v_cnt         : unsigned(10 downto 0) := (others => '0');
    signal irq           : std_logic := '0';

    -- Сигналы синхронизации кадра (CDC px_clk -> m_axi_aclk)
    signal vsync_meta    : std_logic := '0';
    signal vsync_axi     : std_logic := '0';
    signal vsync_axi_d   : std_logic := '0';
    signal vsync_rise    : std_logic := '0';
    signal fifo_rst_int  : std_logic := '0';
    signal rst_cnt       : unsigned(5 downto 0) := (others => '0');

    -- AXI Control Registers
    signal h_cntrl1      : std_logic_vector(31 downto 0);
    signal h_cntrl2      : std_logic_vector(31 downto 0);
    signal v_cntrl1      : std_logic_vector(31 downto 0);
    signal v_cntrl2      : std_logic_vector(31 downto 0);
    signal msbs_px_nco   : std_logic_vector(31 downto 0);
    signal lsbs_px_nco   : std_logic_vector(31 downto 0);
    signal ddr_fbuf_addr : std_logic_vector(31 downto 0);
    signal total_pixels  : std_logic_vector(31 downto 0);
    signal irq_reg       : std_logic_vector(31 downto 0);

    -- AXI DMA Master Registers
    signal ddr_address      : std_logic_vector(31 downto 0) := (others => '0');
    signal ar_valid         : std_logic := '0';
    signal m_axi_rready_int : std_logic := '0';
    signal state_r          : std_logic_vector(7 downto 0) := IDLE;
    signal dma_cnt          : unsigned(22 downto 0) := (others => '0');

    -- Internal VGA signals
    signal px_clk           : std_logic;
    signal px_nco_phase     : std_logic_vector(35 downto 0);
    signal px_nco_cntrl     : std_logic_vector(35 downto 0);
    signal thpixels         : unsigned(11 downto 0);
    signal hpixels          : unsigned(11 downto 0) := x"400";
    signal hpulse           : unsigned(7 downto 0);
    signal hfp              : unsigned(11 downto 0);
    signal hbp              : unsigned(11 downto 0);
    signal hspol            : std_logic;
    signal tvlines          : unsigned(11 downto 0);
    signal vlines           : unsigned(11 downto 0) := x"258";
    signal vpulse           : unsigned(7 downto 0);
    signal vfp              : unsigned(11 downto 0);
    signal vbp              : unsigned(11 downto 0);
    signal vspol            : std_logic;
    signal dma_data         : std_logic_vector(31 downto 0);
    signal rgb_data         : std_logic_vector(31 downto 0) := (others => '0');
    signal vgamem_rd_en     : std_logic;
    signal fifo_readyw      : std_logic;
    signal dma_ready        : std_logic;
    signal dma_rst          : std_logic;
    signal rst_busy_wr      : std_logic;
    signal rst_busy_rd      : std_logic;
    signal rst_ready        : std_logic;
    signal dma_tcnt         : unsigned(24 downto 0);
    signal irq_en           : std_logic;
    signal fifo_wr_en       : std_logic;
    signal brightness       : std_logic_vector(7 downto 0);
    signal brightness32     : std_logic_vector(31 downto 0);
    signal fifo_rd_en_comb  : std_logic;
    signal fifo_empty       : std_logic;
    signal started          : std_logic := '0';
    
    component axi_vga is
    generic (
        C_S_AXI_ADDR_WIDTH : integer := 16;
        C_S_AXI_DATA_WIDTH : integer := 32
    );
    port (
        S_AXI_ACLK       : in  std_logic;
        S_AXI_ARESETN    : in  std_logic;
        S_AXI_AWADDR     : in  std_logic_vector(C_S_AXI_ADDR_WIDTH-1 downto 0);
        S_AXI_AWVALID    : in  std_logic;
        S_AXI_AWREADY    : out std_logic;
        S_AXI_WDATA      : in  std_logic_vector(C_S_AXI_DATA_WIDTH-1 downto 0);
        S_AXI_WSTRB      : in  std_logic_vector((C_S_AXI_DATA_WIDTH/8)-1 downto 0);
        S_AXI_WVALID     : in  std_logic;
        S_AXI_WREADY     : out std_logic;
        S_AXI_BRESP      : out std_logic_vector(1 downto 0);
        S_AXI_BVALID     : out std_logic;
        S_AXI_BREADY     : in  std_logic;
        S_AXI_ARADDR     : in  std_logic_vector(C_S_AXI_ADDR_WIDTH-1 downto 0);
        S_AXI_ARVALID    : in  std_logic;
        S_AXI_ARREADY    : out std_logic;
        S_AXI_RDATA      : out std_logic_vector(C_S_AXI_DATA_WIDTH-1 downto 0);
        S_AXI_RRESP      : out std_logic_vector(1 downto 0);
        S_AXI_RVALID     : out std_logic;
        S_AXI_RREADY     : in  std_logic;
        o_h_ctrl1        : out std_logic_vector(31 downto 0);
        o_h_ctrl2        : out std_logic_vector(31 downto 0);
        o_v_ctrl1        : out std_logic_vector(31 downto 0);
        o_v_ctrl2        : out std_logic_vector(31 downto 0);
        o_px_nco_lsbs    : out std_logic_vector(31 downto 0);
        o_px_nco_msbs    : out std_logic_vector(31 downto 0);
        o_vga_fbuf_addr  : out std_logic_vector(31 downto 0);
        o_total_pixels   : out std_logic_vector(31 downto 0);
        o_irq_reg        : out std_logic_vector(31 downto 0);
        o_brightness     : out std_logic_vector(31 downto 0)
    );
    end component axi_vga;

    component xpm_fifo_async is
        generic (
            FIFO_MEMORY_TYPE   : string := "auto";
            ECC_MODE           : string := "no_ecc";
            RELATED_CLOCKS     : integer := 0;
            FIFO_WRITE_DEPTH   : integer := 4096;
            WRITE_DATA_WIDTH   : integer := 32;
            WR_DATA_COUNT_WIDTH: integer := 12;
            PROG_FULL_THRESH   : integer := 3968;
            FULL_RESET_VALUE   : integer := 0;
            USE_ADV_FEATURES   : string := "0707";
            READ_MODE          : string := "fwft";
            FIFO_READ_LATENCY  : integer := 0;
            READ_DATA_WIDTH    : integer := 32;
            RD_DATA_COUNT_WIDTH: integer := 12;
            PROG_EMPTY_THRESH  : integer := 256;
            DOUT_RESET_VALUE   : string := "0";
            CDC_SYNC_STAGES    : integer := 2;
            WAKEUP_TIME        : integer := 0
        );
        port (
            rst            : in  std_logic;
            wr_clk         : in  std_logic;
            wr_en          : in  std_logic;
            din            : in  std_logic_vector(31 downto 0);
            full           : out std_logic;
            overflow       : out std_logic;
            prog_full      : out std_logic;
            wr_data_count  : out std_logic_vector(11 downto 0);
            almost_full    : out std_logic;
            wr_ack         : out std_logic;
            wr_rst_busy    : out std_logic;
            rd_clk         : in  std_logic;
            rd_en          : in  std_logic;
            dout           : out std_logic_vector(31 downto 0);
            empty          : out std_logic;
            underflow      : out std_logic;
            rd_rst_busy    : out std_logic;
            prog_empty     : out std_logic;
            rd_data_count  : out std_logic_vector(11 downto 0);
            almost_empty   : out std_logic;
            data_valid     : out std_logic;
            sleep          : in  std_logic;
            injectsbiterr  : in  std_logic;
            injectdbiterr  : in  std_logic;
            sbiterr        : out std_logic;
            dbiterr        : out std_logic
        );
    end component;

    component nco36_o36 is
        port (
            clk         : in  std_logic;
            cntrl       : in  std_logic_vector(35 downto 0);
            phase_shift : in  std_logic_vector(35 downto 0);
            phase       : out std_logic_vector(35 downto 0)
        );
    end component;

    component BUFG is
        port (
            O : out std_logic;
            I : in  std_logic
        );
    end component;
    
    component lcd_dctrl_en is
     Port ( 
        clk          : in  STD_LOGIC;
        s_brightness : in  std_logic_vector(7 downto 0);
        lcd_dctrl    : out STD_LOGIC
     );
    end component lcd_dctrl_en;

begin
    brightness_0 : lcd_dctrl_en
     Port map ( 
        clk          => s_axi_aclk,
        s_brightness => brightness,
        lcd_dctrl    => lcd_dctrl
     );

    m_axi_rready <= m_axi_rready_int;
    fifo_wr_en   <= m_axi_rvalid and m_axi_rready_int;

    h_sync <= h_sync_r when hspol = '1' else not h_sync_r;
    v_sync <= v_sync_r when vspol = '1' else not v_sync_r;
    
    r <= rgb_data(23 downto 16) when (vgamem_rd_en = '1') else (others => '0');
    g <= rgb_data(15 downto 8)  when (vgamem_rd_en = '1') else (others => '0');
    b <= rgb_data(7 downto 0)   when (vgamem_rd_en = '1') else (others => '0');

    -- Распаковка управляющих регистров
    thpixels <= unsigned(h_cntrl1(11 downto 0));
    hpixels  <= unsigned(h_cntrl1(23 downto 12));
    hpulse   <= unsigned(h_cntrl1(31 downto 24));
    hfp      <= unsigned(h_cntrl2(11 downto 0));
    hbp      <= unsigned(h_cntrl2(23 downto 12));
    hspol    <= h_cntrl2(31);
    
    tvlines  <= unsigned(v_cntrl1(11 downto 0));
    vlines   <= unsigned(v_cntrl1(23 downto 12));
    vpulse   <= unsigned(v_cntrl1(31 downto 24));
    vfp      <= unsigned(v_cntrl2(11 downto 0));
    vbp      <= unsigned(v_cntrl2(23 downto 12));
    vspol    <= v_cntrl2(31);

    px_nco_cntrl(35 downto 32) <= msbs_px_nco(3 downto 0);
    px_nco_cntrl(31 downto 0)  <= lsbs_px_nco;
    
    vgamem_rd_en <= '1' when (started = '1') and (h_cnt < hpixels) and (v_cnt < vlines) else '0';

    dma_ready   <= total_pixels(31);
    dma_rst     <= total_pixels(30);
    rst_ready   <= not (rst_busy_wr or rst_busy_rd);
    dma_tcnt    <= shift_left(resize(unsigned(total_pixels(22 downto 0)), 25), 2) - 128;
    irq_en      <= irq_reg(0);
    frm_cpt_irq <= irq;

    dma_data <= m_axi_rdata;
    lcd_dclk <= px_clk;
    lcd_de   <= vgamem_rd_en;

    -- Развертка в домене px_clk
    process(px_clk)
    begin
        if rising_edge(px_clk) then        
            if dma_rst = '1' or dma_ready = '0' then
                h_cnt    <= (others => '0');
                v_cnt    <= (others => '0');
                h_sync_r <= '0';
                v_sync_r <= '0';
                started  <= '0';
            elsif started = '0' then
                if fifo_empty = '0' then
                    started <= '1';
                end if;
            else
                if (h_cnt >= thpixels - 1) then
                    h_cnt <= (others => '0');
                    if (v_cnt >= tvlines - 1) then
                        v_cnt <= (others => '0');
                    else
                        v_cnt <= v_cnt + 1;
                    end if;
                else
                    h_cnt <= h_cnt + 1;
                end if;
        
                if (h_cnt >= (hpixels + hfp) and h_cnt < (hpixels + hfp + hpulse)) then
                    h_sync_r <= '1';
                else
                    h_sync_r <= '0';
                end if;
        
                if (v_cnt >= (vlines + vfp) and v_cnt < (vlines + vfp + vpulse)) then
                    v_sync_r <= '1';
                else
                    v_sync_r <= '0';
                end if;
            end if;
        end if;
    end process;

    -- Синхронизация VSYNC в домен m_axi_aclk
    process(m_axi_aclk)
    begin
        if rising_edge(m_axi_aclk) then
            vsync_meta  <= v_sync_r;
            vsync_axi   <= vsync_meta;
            vsync_axi_d <= vsync_axi;
            vsync_rise  <= vsync_axi and (not vsync_axi_d);
        end if;
    end process;

    -- AXI Master DMA Processing с привязкой начала кадра к VSYNC
    process(m_axi_aclk)
    begin
        if rising_edge(m_axi_aclk) then
            if dma_rst = '1' or dma_ready = '0' then
                state_r          <= IDLE;
                ar_valid         <= '0';
                m_axi_rready_int <= '0';
                irq              <= '0';
                ddr_address      <= ddr_fbuf_addr;
                dma_cnt          <= (others => '0');
            else
                case state_r is
                    when WAIT_VSYNC =>
                        irq <= '0';
                        if vsync_rise = '1' then
                            ddr_address <= ddr_fbuf_addr;
                            dma_cnt     <= (others => '0');
                            state_r     <= IDLE;
                        end if;

                    when IDLE =>
                        irq <= '0';
                        if (rst_ready = '1' and fifo_readyw = '0') then
                            ar_valid <= '1';
                            state_r  <= ADDR_READY;
                        end if;

                    when ADDR_READY =>
                        if (m_axi_arready = '1') then
                            ar_valid         <= '0';
                            m_axi_rready_int <= '1';
                            state_r          <= READ;
                        end if;

                    when READ =>
                        if (m_axi_rlast = '1') then
                            m_axi_rready_int <= '0';
                            if (dma_cnt < dma_tcnt) then
                                ddr_address <= std_logic_vector(unsigned(ddr_address) + 128);
                                dma_cnt     <= dma_cnt + 128;
                                state_r     <= IDLE;
                            else
                                irq     <= irq_en;
                                state_r <= WAIT_VSYNC;
                            end if;
                        end if;

                    when others =>
                        state_r <= WAIT_VSYNC;
                end case;
            end if;
        end if;
    end process;

    m_axi_arprot  <= "000";
    m_axi_arsize  <= "010";
    m_axi_arlen   <= x"1F";
    m_axi_arburst <= "01";
    m_axi_araddr  <= ddr_address;
    m_axi_arvalid <= ar_valid;

    px_clk_bufg : BUFG
        port map (
            O => px_clk,
            I => px_nco_phase(35)
        );

    i_axi_vga_ctrl : axi_vga
    generic map(
        C_S_AXI_ADDR_WIDTH => 16,
        C_S_AXI_DATA_WIDTH => 32
    )
    port map (
        S_AXI_ACLK       => s_axi_aclk,
        S_AXI_ARESETN    => s_axi_aresetn,
        S_AXI_AWADDR     => s_axi_awaddr(15 downto 0),
        S_AXI_AWVALID    => s_axi_awvalid,
        S_AXI_AWREADY    => s_axi_awready,
        S_AXI_WDATA      => s_axi_wdata,
        S_AXI_WSTRB      => s_axi_wstrb,
        S_AXI_WVALID     => s_axi_wvalid,
        S_AXI_WREADY     => s_axi_wready,
        S_AXI_BRESP      => s_axi_bresp,
        S_AXI_BVALID     => s_axi_bvalid,
        S_AXI_BREADY     => s_axi_bready,
        S_AXI_ARADDR     => s_axi_araddr(15 downto 0),
        S_AXI_ARVALID    => s_axi_arvalid,
        S_AXI_ARREADY    => s_axi_arready,
        S_AXI_RDATA      => s_axi_rdata,
        S_AXI_RRESP      => s_axi_rresp,
        S_AXI_RVALID     => s_axi_rvalid,
        S_AXI_RREADY     => s_axi_rready,
        o_h_ctrl1        => h_cntrl1,
        o_h_ctrl2        => h_cntrl2,
        o_v_ctrl1        => v_cntrl1,
        o_v_ctrl2        => v_cntrl2,
        o_px_nco_lsbs    => lsbs_px_nco,
        o_px_nco_msbs    => msbs_px_nco,
        o_vga_fbuf_addr  => ddr_fbuf_addr,
        o_total_pixels   => total_pixels,
        o_irq_reg        => irq_reg,
        o_brightness     => brightness32
    );
    
    brightness <= brightness32(7 downto 0);

    fifo_rd_en_comb <= vgamem_rd_en when (started = '1' and fifo_empty = '0' and dma_ready = '1' and rst_ready = '1') else '0';

    fifo_inst : xpm_fifo_async
        generic map (
            FIFO_MEMORY_TYPE    => "auto",
            ECC_MODE            => "no_ecc",
            RELATED_CLOCKS      => 0,
            FIFO_WRITE_DEPTH    => 4096,
            WRITE_DATA_WIDTH    => 32,
            WR_DATA_COUNT_WIDTH => 12,
            PROG_FULL_THRESH    => 3968,
            FULL_RESET_VALUE    => 0,
            USE_ADV_FEATURES    => "0707",
            READ_MODE           => "fwft",
            FIFO_READ_LATENCY   => 0,
            READ_DATA_WIDTH     => 32,
            RD_DATA_COUNT_WIDTH => 12,
            PROG_EMPTY_THRESH   => 256,
            DOUT_RESET_VALUE    => "0",
            CDC_SYNC_STAGES     => 2,
            WAKEUP_TIME         => 0
        )
        port map (
            rst            => dma_rst,
            wr_clk         => m_axi_aclk,
            wr_en          => fifo_wr_en,
            din            => dma_data,
            full           => open,
            overflow       => open,
            prog_full      => fifo_readyw,
            wr_data_count  => open,
            almost_full    => open,
            wr_ack         => open,
            wr_rst_busy    => rst_busy_wr,
            rd_clk         => px_clk,
            rd_en          => fifo_rd_en_comb,
            dout           => rgb_data,
            empty          => fifo_empty,
            underflow      => open,
            rd_rst_busy    => rst_busy_rd,
            prog_empty     => open,
            rd_data_count  => open,
            almost_empty   => open,
            data_valid     => open,
            sleep          => '0',
            injectsbiterr  => '0',
            injectdbiterr  => '0',
            sbiterr        => open,
            dbiterr        => open
        );

    px_nco : nco36_o36
        port map (
            clk         => vga_clk,
            cntrl       => px_nco_cntrl,
            phase_shift => (others => '0'),
            phase       => px_nco_phase
        );

end architecture rtl;

-- Модуль NCO
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity nco36_o36 is
    port (
        clk         : in  std_logic;
        cntrl       : in  std_logic_vector(35 downto 0);
        phase_shift : in  std_logic_vector(35 downto 0);
        phase       : out std_logic_vector(35 downto 0)
    );
end entity nco36_o36;

architecture rtl of nco36_o36 is
    signal phase_acc : unsigned(35 downto 0) := (others => '0');
begin
    process(clk)
    begin
        if rising_edge(clk) then
            phase_acc <= phase_acc + unsigned(cntrl);
            phase     <= std_logic_vector(phase_acc);
        end if;
    end process;
end architecture rtl;
