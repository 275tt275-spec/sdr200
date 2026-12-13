library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use IEEE.MATH_REAL.ALL; -- Добавлена библиотека для генерации синуса (sign, sin, math_2_pi)

entity audio_input_tb is
-- У тестбенча нет внешних портов
end audio_input_tb;

architecture Behavioral of audio_input_tb is

    -- Компонент тестируемого модуля (UUT)
    component audio_input
        Port ( 
            aclk              : in STD_LOGIC;
            s_axis_tdata      : in STD_LOGIC_VECTOR (23 downto 0);
            s_axis_tvalid     : in STD_LOGIC;
            m_axis_tdata      : out STD_LOGIC_VECTOR (23 downto 0);
            m_axis_tvalid     : out STD_LOGIC;
            s_axis_cfg_tdata  : in STD_LOGIC_VECTOR (31 downto 0);
            s_axis_cfg_tdest  : in STD_LOGIC_VECTOR (0 downto 0);
            s_axis_cfg_tvalid : in STD_LOGIC;
            overflow          : out STD_LOGIC
        );
    end component;

    -- Временные и частотные константы
    constant CLK_PERIOD   : time := 8.138 ns;  -- 1 / 122.88 МГц
    constant SAMPLE_RATIO : integer := 7680;   -- 122.88 МГц / 16 кГц
    
    -- Параметры тестового синуса
    constant AUDIO_FREQ   : real := 1000.0;    -- Частота синуса 1 кГц
    constant SAMPLE_FREQ  : real := 16000.0;   -- Частота дискретизации 16 кГц

    -- Сигналы для подключения к UUT
    signal aclk              : std_logic := '0';
    signal s_axis_tdata      : std_logic_vector(23 downto 0) := (others => '0');
    signal s_axis_tvalid     : std_logic := '0';
    signal m_axis_tdata      : std_logic_vector(23 downto 0);
    signal m_axis_tvalid     : std_logic;
    signal s_axis_cfg_tdata  : std_logic_vector(31 downto 0) := (others => '0');
    signal s_axis_cfg_tdest  : std_logic_vector(0 downto 0) := (others => '0');
    signal s_axis_cfg_tvalid : std_logic := '0';
    signal overflow          : std_logic;

    -- Сигнал завершения симуляции
    signal sim_done          : boolean := false;

begin

    -- Ввод тестируемого модуля (Unit Under Test)
    uut: audio_input
        port map (
            aclk              => aclk,
            s_axis_tdata      => s_axis_tdata,
            s_axis_tvalid     => s_axis_tvalid,
            m_axis_tdata      => m_axis_tdata,
            m_axis_tvalid     => m_axis_tvalid,
            s_axis_cfg_tdata  => s_axis_cfg_tdata,
            s_axis_cfg_tdest  => s_axis_cfg_tdest,
            s_axis_cfg_tvalid => s_axis_cfg_tvalid,
            overflow          => overflow
        );

    -- Генератор тактовой частоты (122.88 МГц)
    clk_process : process
    begin
        while not sim_done loop
            aclk <= '0';
            wait for CLK_PERIOD / 2;
            aclk <= '1';
            wait for CLK_PERIOD / 2;
        end loop;
        wait;
    end process;

    -- Процесс генерации Full-Scale синусоидального аудиосигнала (16 кГц)
    audio_stim_process : process
        variable sample_idx : integer := 0;
        variable native_sin : real;
        variable scaled_sin : integer;
    begin
        wait for CLK_PERIOD * 10; -- Начальная пауза для стабилизации

        while not sim_done loop
            -- 1. Вычисляем значение синуса для текущего шага времени дискретизации
            -- Формула: sin(2 * pi * F_audio * (sample_idx / F_sample))
            native_sin := sin(MATH_2_PI * AUDIO_FREQ * (real(sample_idx) / SAMPLE_FREQ));
            
            -- 2. Масштабируем до Full-Scale знакового 24-битного диапазона
            -- Максимальное положительное значение: 2^23 - 1 = 8388607 (0x7FFFFF)
            scaled_sin := integer(native_sin * 8388607.0);
            
            -- 3. Выставляем данные на шину AXIS
            s_axis_tvalid <= '1';
            s_axis_tdata  <= std_logic_vector(to_signed(scaled_sin, 24));
            wait for CLK_PERIOD;
            
            -- Сбрасываем валидность на оставшееся время между семплами (7679 тактов)
            s_axis_tvalid <= '0';
 --           s_axis_tdata  <= (others => '0');
            wait for CLK_PERIOD * (SAMPLE_RATIO - 1);
            
            -- Инкрементируем индекс семпла
            sample_idx := sample_idx + 1;
        end loop;
        wait;
    end process;

    -- Основной управляющий процесс симуляции (Сценарий)
    stim_process: process
    begin
        -- Ожидание стабилизации схемы
        wait for CLK_PERIOD * 20;

        -- Сценарий 1: Усиление 0 (Без изменений, синус идет "как есть")
        -- Так как вход уже Full-Scale, на выходе должен быть чистый синус без искажений и переполнений
        s_axis_cfg_tdata  <= x"00000001"; -- gain_correct = "000"
        s_axis_cfg_tdest <= "1";
        s_axis_cfg_tvalid <= '1';
        wait for CLK_PERIOD;
        s_axis_cfg_tvalid <= '0';
        
        -- Пропускаем 4 полных периодов синуса (16 семплов на период * 4 = 64 семплов)
        wait for SAMPLE_RATIO * CLK_PERIOD * 64;

        -- Сценарий 2: Минимальное усиление (shift_left на 1 бит, умножение на 2)
        -- Входной сигнал Full-Scale при умножении на 2 гарантированно вызовет ограничение (Saturating)
        -- Вы сможете проверить, как округлый синус превращается в меандр с ограничением на полках 0x7FFFFF и 0x800000
        s_axis_cfg_tdata  <= x"00000002"; -- gain_correct = "001"
         s_axis_cfg_tdest <= "1";
        s_axis_cfg_tvalid <= '1';
        wait for CLK_PERIOD;
        s_axis_cfg_tvalid <= '0';
        
        -- Пропускаем 2 полных периодов синуса (16 семплов на период * 2 = 32 семплов)
        wait for SAMPLE_RATIO * CLK_PERIOD * 32;
        s_axis_cfg_tdata  <= x"00000003"; -- gain_correct = "001"
        s_axis_cfg_tdest <= "1";
        s_axis_cfg_tvalid <= '1';
        wait for CLK_PERIOD;
        s_axis_cfg_tvalid <= '0';
        
        -- Наблюдаем за жестким ограничением синуса и флагом overflow
        wait for SAMPLE_RATIO * CLK_PERIOD * 40;

        -- Остановка симуляции
        sim_done <= true;
        wait;
    end process;

end Behavioral;
