----------------------------------------------------------------------------------
-- Testbench for RXA_channel with 5.005 MHz Sine Input & 5.0 MHz DDS Config
-- Clock: aclk = 122.88 MHz (Period ~ 8.138 ns)
----------------------------------------------------------------------------------

library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use IEEE.MATH_REAL.ALL; -- Необходима для функций SIGN, SIN, MATH_PI

entity tb_RXA_channel is
-- Тестбэнч не имеет внешних портов
end tb_RXA_channel;

architecture Behavioral of tb_RXA_channel is

    -- Компонент тестируемого модуля (UUT)
    component RXA_channel
        Port ( 
            m_axis_data_tdata   : out STD_LOGIC_VECTOR (31 downto 0);
            m_axis_data_tuser   : out STD_LOGIC_VECTOR (0 downto 0);
            m_axis_data_tvalid  : out STD_LOGIC;
            s_axis_signal_tdata : in  STD_LOGIC_VECTOR (15 downto 0);
            dds_value           : in  STD_LOGIC_VECTOR (31 downto 0);
            dds_valid           : in  STD_LOGIC;
            aresetn             : in  STD_LOGIC;
            aclk                : in  STD_LOGIC
        );
    end component;

    -- Сигналы для подключения к UUT
    signal m_axis_data_tdata   : STD_LOGIC_VECTOR (31 downto 0);
    signal m_axis_data_tuser   : STD_LOGIC_VECTOR (0 downto 0);
    signal m_axis_data_tvalid  : STD_LOGIC;
    signal s_axis_signal_tdata : STD_LOGIC_VECTOR (15 downto 0) := (others => '0');
    signal dds_value           : STD_LOGIC_VECTOR (31 downto 0) := (others => '0');
    signal dds_valid           : STD_LOGIC := '0';
    signal aresetn             : STD_LOGIC := '0';
    signal aclk                : STD_LOGIC := '0';

    -- Определение периода тактовой частоты: 1 / 122.88 MHz = 8.13802083 ns
    constant CLK_PERIOD : time := 8138 ps; 
    
    -- Сигнал для остановки симуляции
    signal simulation_end : boolean := false;

begin

    -- Инстанцирование тестируемого модуля (Unit Under Test)
    uut: RXA_channel
        port map (
            m_axis_data_tdata   => m_axis_data_tdata,
            m_axis_data_tuser   => m_axis_data_tuser,
            m_axis_data_tvalid  => m_axis_data_tvalid,
            s_axis_signal_tdata => s_axis_signal_tdata,
            dds_value           => dds_value,
            dds_valid           => dds_valid,
            aresetn             => aresetn,
            aclk                => aclk
        );

    -- Процесс генерации тактового сигнала (122.88 МГц)
    clk_process : process
    begin
        while not simulation_end loop
            aclk <= '0';
            wait for CLK_PERIOD / 2;
            aclk <= '1';
            wait for CLK_PERIOD / 2;
        end loop;
        wait;
    end process;

    -- Стимулирующий процесс (Подача сигналов и генерация синусоиды)
    stim_proc: process
        -- Параметры для генерации синусоиды 5.005 МГц при тактовой 122.88 МГц
        constant F_CLK   : real := 122.88e6;
        constant F_SINE  : real := 1.005e6;
        constant AMPL    : real := 32767.0; -- Полная шкала для signed 16-bit
        variable sample  : integer;
        variable phase   : real := 0.0;
        variable phase_step : real := (2.0 * MATH_PI * F_SINE) / F_CLK;
    begin		
        -- Сброс системы на старте
        aresetn             <= '0';
        dds_valid           <= '0';
        dds_value           <= (others => '0');
        s_axis_signal_tdata <= (others => '0');
        wait for CLK_PERIOD * 10;
        
        -- Снимаем сброс
        aresetn <= '1';
        wait for CLK_PERIOD * 5;

        -- Настройка DDS на частоту 5.0 МГц (FTW = 174762667 = 0x0A6AAAAB)
        wait until rising_edge(aclk);
        dds_value <= x"0A6AAAAB"; 
        dds_valid <= '1';
        
        wait until rising_edge(aclk);
        dds_valid <= '0'; -- Сбрасываем валидность после настройки

        -- Бесконечный (до конца теста) цикл генерации синусоиды на входе
        while not simulation_end loop
            wait until rising_edge(aclk);
            
            -- Вычисляем значение синуса и переводим в целое число
            sample := integer(round(AMPL * sin(phase)));
            s_axis_signal_tdata <= std_logic_vector(to_signed(sample, 16));
            
            -- Инкрементируем фазу и удерживаем в пределах 2*PI
            phase := phase + phase_step;
            if phase >= (2.0 * MATH_PI) then
                phase := phase - (2.0 * MATH_PI);
            end if;
        end loop;

        wait;
    end process;

    -- Процесс автоматического завершения теста после накопления отсчетов
    simulation_control: process
    begin
        -- Даем схеме поработать 4000 тактов (~32 мкс) для прохождения фильтров CIC и FIR
        wait for CLK_PERIOD * 400000;
        simulation_end <= true;
        wait;
    end process;

end Behavioral;
