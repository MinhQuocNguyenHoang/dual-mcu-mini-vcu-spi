# Flowcharts (UML Activity / Rhapsody Style) — `esp32_console.c`

Module nguồn: `firmware/mcu1_esp32/main/esp32_console.c` | Header: `esp32_console.h`, `hal_time.h`, `hal_console.h`

---

## 1. `esp32_console_init()`
```mermaid
flowchart TD
    S(["Start: esp32_console_init()"])
    A1["setvbuf(stdout, NULL, _IONBF, 0)\n(Tat bo dem stdout de log in ra PC tuc thi)"]
    E(["End"])
    S --> A1 --> E
```

---

## 2. `hal_time_get_ms()`
```mermaid
flowchart TD
    S(["Start: hal_time_get_ms()"])
    A1["time_us = esp_timer_get_time()"]
    D1{"time_us < 0 ?"}
    E0(["Return 0"])
    E1(["Return (uint32_t)(time_us / 1000)"])

    S --> A1 --> D1
    D1 -- "Yes" --> E0
    D1 -- "No" --> E1
```

---

## 3. `hal_console_log(line)`
```mermaid
flowchart TD
    S(["Start: hal_console_log(line)"])
    D1{"line == NULL ?"}
    E(["End"])
    A1["printf('%s\n', line)\n(Xuat qua USB-UART0 115200 bps — chi goi o Task)"]

    S --> D1
    D1 -- "Yes" --> E
    D1 -- "No" --> A1 --> E
```
