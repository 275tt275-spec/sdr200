library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity tb_zynq_lvds_tx is
-- У тестбенча нет внешних портов
end tb_zynq_lvds_tx;

architecture Behavioral of tb_zynq_lvds_tx is

    -- 1. Объявление тестируемого компонента (UUT)
    component zynq_lvds_tx
        Port (
            aclk          : in  std_logic;
            aresetn       : in  std_logic;
            s_axis_tdata  : in  std_logic_vector(31 downto 0);
            s_axis_tvalid : in  std_logic;
            s_axis_tready : out std_logic;
            lvds_clk_p    : out std_logic;
            lvds_clk_n    : out std_logic;
            lvds_data_p   : out std_logic;
            lvds_data_n   : out std_logic
        );
    end component;

    -- 2. Внутренние сигналы для подключения к UUT
    signal aclk          : std_logic := '0';
    signal aresetn       : std_logic := '0';
    signal s_axis_tdata  : std_logic_vector(31 downto 0) := (others => '0');
    signal s_axis_tvalid : std_logic := '0';
    signal s_axis_tready : std_logic;
    
    signal lvds_clk_p    : std_logic;
    signal lvds_clk_n    : std_logic;
    signal lvds_data_p   : std_logic;
    signal lvds_data_n   : std_logic;

    -- Константы тактовых частот и периодов
    -- 122.88 МГц => Период равен 1 / 122_880_000 = 8.138020833... нс
    constant ACLK_PERIOD : time := 8138 ps; 
    
    -- 256 кГц => Период равен 1 / 256_000 = 3906.25 нс = 3.90625 мкс
    constant VALID_PERIOD : time := 3906250 ps; 

    -- Флаг для остановки симуляции по завершении теста
    signal simulation_end : boolean := false;

begin

    -- 3. Создание экземпляра тестируемого модуля
    uut: zynq_lvds_tx
        port map (
            aclk          => aclk,
            aresetn       => aresetn,
            s_axis_tdata  => s_axis_tdata,
            s_axis_tvalid => s_axis_tvalid,
            s_axis_tready => s_axis_tready,
            lvds_clk_p    => lvds_clk_p,
            lvds_clk_n    => lvds_clk_n,
            lvds_data_p   => lvds_data_p,
            lvds_data_n   => lvds_data_n
        );

    ---------------------------------------------------------------------------
    -- Генератор системного клока aclk (122.88 МГц)
    ---------------------------------------------------------------------------
    aclk_process : process
    begin
        while not simulation_end loop
            aclk <= '0';
            wait for ACLK_PERIOD / 2;
            aclk <= '1';
            wait for ACLK_PERIOD / 2;
        end loop;
        wait;
    end process;

    ---------------------------------------------------------------------------
    -- Главный процесс стимуляции (Подача сброса и генерация потока 256 кГц)
    ---------------------------------------------------------------------------
    stim_process : process
        variable sample_cnt : integer := 1;
    begin
        -- Шаг 1: Удерживаем сброс (активный '0') в течение нескольких тактов
        aresetn       <= '0';
        s_axis_tvalid <= '0';
        s_axis_tdata  <= (others => '0');
        wait for 100 ns;
        
        -- Снимаем сброс синхронно с фронтом aclk
        wait until rising_edge(aclk);
        aresetn <= '1';
        wait for 200 ns; -- Небольшая пауза после сброса для стабилизации FIFO

        -- Шаг 2: Цикл генерации кадра из 256 сэмплов с частотой 256 кГц
        report "Запуск генерации кадра: 256 сэмплов с частотой 256 кГц";
        
        while sample_cnt <= 1024 loop
            -- Ждем начала следующего интервала частоты 256 кГц
            -- (вычитаем 1 такт aclk, чтобы valid совпал строго с фронтом клока)
            wait for VALID_PERIOD - ACLK_PERIOD;
            wait until rising_edge(aclk);
            
            -- Выставляем данные и валидность
            s_axis_tvalid <= '1';
            s_axis_tdata  <= std_logic_vector(to_unsigned(sample_cnt, 32));
            
            -- Ждем один такт частоты aclk, пока передатчик защелкнет данные
            wait until rising_edge(aclk);
            
            -- Если FIFO передатчика было готово (tready='1'), сэмпл считается успешно переданным
            if s_axis_tready = '1' then
                sample_cnt := sample_cnt + 1;
            else
                report "Предупреждение: FIFO заполнено, повтор попытки для сэмпла " & integer'image(sample_cnt);
            end if;
            
            -- Снимаем валидность (сигнал valid вернется в '1' только через период 256 кГц)
            s_axis_tvalid <= '0';
            s_axis_tdata  <= (others => '0');
        end loop;

        report "Кадр из 256 сэмплов успешно сгенерирован и отправлен в FIFO";

        -- Шаг 3: Даем время передатчику полностью вытолкнуть данные из FIFO в дифпары
        -- На скорости 10 Мбит/с передача 1024 байт займет примерно 1 миллисекунду.
        wait for 1200 us;

        -- Завершаем симуляцию
        report "Тестирование успешно завершено.";
        simulation_end <= true;
        wait;
    end process;

end Behavioral;
