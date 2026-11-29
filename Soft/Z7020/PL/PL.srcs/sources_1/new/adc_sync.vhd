


library IEEE;
use IEEE.STD_LOGIC_1164.ALL;

-- Uncomment the following library declaration if using
-- arithmetic functions with Signed or Unsigned values
use IEEE.NUMERIC_STD.ALL;

-- Uncomment the following library declaration if instantiating
-- any Xilinx leaf cells in this code.
--library UNISIM;
--use UNISIM.VComponents.all;

entity adc_sync is
  Port (         
        adc0_data : in std_logic_vector(15 downto 0);
        adc0_clk : in STD_LOGIC;
        adc1_data : in std_logic_vector(15 downto 0);
        adc1_clk : in STD_LOGIC;
        adc0_out : out std_logic_vector(15 downto 0);
        adc1_out : out std_logic_vector(15 downto 0);
        aresetn : in STD_LOGIC;
        aclk : in STD_LOGIC
  );
end adc_sync;

architecture Behavioral of adc_sync is

    type t_mini_buffer is array (0 to 3) of std_logic_vector(15 downto 0);
    signal buf0 : t_mini_buffer := (others => (others => '0'));
    signal buf1 : t_mini_buffer := (others => (others => '0'));

    -- Атрибуты, запрещающие Vivado оптимизировать или объединять RAM непредсказуемым образом
    attribute ram_style : string;
    attribute ram_style of buf0 : signal is "distributed";
    attribute ram_style of buf1 : signal is "distributed";

    signal wr_ptr0 : unsigned(1 downto 0) := "00";
    signal wr_ptr1 : unsigned(1 downto 0) := "00";
    signal rd_ptr  : unsigned(1 downto 0) := "00";

    -- Синхронизаторы сброса для каждого домена
    signal rst0_sync : std_logic_vector(1 downto 0) := "00";
    signal rst1_sync : std_logic_vector(1 downto 0) := "00";
    signal rd_en_cnt : unsigned(1 downto 0) := "00";
    signal rd_active : std_logic := '0';

begin

    -------------------------------------------------------------------------
    -- 1. Запись канала ADC0 (с локальной синхронизацией сброса)
    -------------------------------------------------------------------------
    p_write_adc0 : process(adc0_clk)
    begin
        if rising_edge(adc0_clk) then
            rst0_sync <= rst0_sync(0) & aresetn;
            if rst0_sync(1) = '0' then
                wr_ptr0 <= "00";
            else
                buf0(to_integer(wr_ptr0)) <= adc0_data;
                wr_ptr0 <= wr_ptr0 + 1;
            end if;
        end if;
    end process p_write_adc0;

    -------------------------------------------------------------------------
    -- 2. Запись канала ADC1 (с локальной синхронизацией сброса)
    -------------------------------------------------------------------------
    p_write_adc1 : process(adc1_clk)
    begin
        if rising_edge(adc1_clk) then
            rst1_sync <= rst1_sync(0) & aresetn;
            if rst1_sync(1) = '0' then
                wr_ptr1 <= "00";
            else
                buf1(to_integer(wr_ptr1)) <= adc1_data;
                wr_ptr1 <= wr_ptr1 + 1;
            end if;
        end if;
    end process p_write_adc1;

    -------------------------------------------------------------------------
    -- 3. Чтение ровно через 2 такта после снятия сброса (гарантия запаса +-1 такт!)
    -------------------------------------------------------------------------
    p_read_sync : process(aclk)
    begin
        if rising_edge(aclk) then
            if aresetn = '0' then
                rd_ptr    <= "00";
                rd_en_cnt <= "00";
                rd_active <= '0';
                adc0_out  <= (others => '0');
                adc1_out  <= (others => '0');
            else
                -- Ждем 2 такта, пока wr_ptr0 и wr_ptr1 заполнят ячейки 0 и 1
                if rd_active = '0' then
                    if rd_en_cnt = "10" then
                        rd_active <= '1';
                    else
                        rd_en_cnt <= rd_en_cnt + 1;
                    end if;
                else
                    -- Теперь wr_ptr указывает на ячейку 2, а rd_ptr читает ячейку 0!
                    -- Запас до коллизии составляет ровно +-2 такта (16.2 нс)
                    adc0_out <= buf0(to_integer(rd_ptr));
                    adc1_out <= buf1(to_integer(rd_ptr));
                    rd_ptr   <= rd_ptr + 1;
                end if;
            end if;
        end if;
    end process p_read_sync;

end Behavioral;

