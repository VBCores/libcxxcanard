# libcxxcanard

`libcxxcanard` - небольшая C++17-обертка над
[libcanard](https://github.com/OpenCyphal/libcanard). Библиотека оставляет
транспортную модель близкой к libcanard, но убирает повторяющийся код
сериализации, подписок и настройки provider.

Текущий верхнеуровневый API:

- `CyphalInterface` владеет CAN provider, allocator, очередями и подписками.
- `EmbeddedCyphal` наследуется от `CyphalInterface`; `ArduinoCyphal` наследуется от `EmbeddedCyphal`.
- `make_cyphal<T>(...)` - предпочтительный способ создать embedded node, потому что после него работает `shared_from_this()`.
- `AbstractSubscription<T>` остается для class-style обработчиков.
- `subscribe(port, callback)` и `subscribe(port, kind, callback)` доступны для callback-style обработчиков.
- `cyphal_common_types.hpp` дает короткие алиасы: `UInt32`, `Float32`, `CyphalString`, `Bytes`, `Empty` и др.
  В non-Arduino сборках также есть `String` как алиас для `CyphalString`; в Arduino остается штатный `String`.

Установите Doxygen. [Руководство пользователя](docs/index.rst) можно собрать локально в виртуальном окружении командой `python -m pip install -r docs/requirements.txt && make docs`. Откройте `docs/_build/html/index.html`.

## Платформы

### Arduino

Arduino использует готовую библиотеку в `src/`. Команда `make arduino-check` проверяет, изменит ли повторная упаковка файлы в `src/`. Она не меняет рабочие файлы. Чтобы обновить пакет, выполните `make arduino-pack`. Прежнее имя `make arduino-lib` также работает.

Скетчи лежат в [examples/Arduino](examples/Arduino/README_ru.md). Минимальная
форма:

```cpp
#include <VBCoreG4_arduino_system.h>
#include <cyphal.h>
#include <cyphal_common_types.hpp>

CanFD canfd;
std::shared_ptr<ArduinoCyphal<>> cyphal;

void setup() {
    SystemClock_Config();
    canfd.init();
    canfd.write_default_params();
    canfd.apply_config();

    cyphal = make_cyphal<ArduinoCyphal<>>(
        canfd.get_hfdcan(),
        42,
        "org.example.node"
    );
    cyphal->begin();
}

void loop() {
    cyphal->cyphal_loop();
}
```

### Linux / CMake

Linux использует SocketCAN через `cyphal/providers/LinuxCAN.h`. Примеры в
[examples/Linux](examples/Linux/README_ru.md) - обычные CMake executables; там же
показано, как подключить `libcxxcanard` и DSDL-репозитории проекта.

Нужно:

- CMake и C++17 compiler.
- `nnvg` или `uv` для Nunavut codegen.
- SocketCAN interface, например `vcan1.3` или `can0`.

Типовой CMake:

```cmake
find_package(Threads REQUIRED)

add_subdirectory(libcxxcanard)
include(libcxxcanard/examples/cyphal_types.cmake)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE libcxxcanard Threads::Threads)
target_include_directories(app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/libcxxcanard
    ${CMAKE_CURRENT_SOURCE_DIR}/libcxxcanard/libs
)
cyphal_add_dsdl_types(app
    TYPE_REPOS
        ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/public_regulated_data_types
        ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/voltbro
)
```

### STM32 HAL

См. [пример эхо на STM32G4](examples/STM32HAL/README_ru.md) с провайдером `G4CAN`.

## Callback-Style Subscribe

`subscribe(port, callback)` подписывает на message. Payload type выводится из
аргумента callback.

```cpp
cyphal->subscribe(5000, [](const UInt32& msg, CanardRxTransfer*) {
    Serial.println(msg.value);
});
```

Для services или других transfer kinds передайте kind явно:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;
using EchoResponse = voltbro_echo_echo_service_Response_1_0;

cyphal->subscribe(101, CanardTransferKindRequest,
    [&](const EchoRequest& request, CanardRxTransfer* transfer) {
        EchoResponse response{};
        response.pong = request.ping;
        cyphal->send_response(&response, transfer);
    }
);
```

Если тип не выводится, укажите payload явно:

```cpp
cyphal->subscribe<UInt32>(5000, my_callable);
```

## Class-Style Subscribe

Class-style подписки удобны, когда handler хранит состояние или является частью
класса node.

```cpp
class UInt32Sub : public AbstractSubscription<UInt32> {
public:
    explicit UInt32Sub(InterfacePtr interface)
        : AbstractSubscription<UInt32>(interface, 5000) {}

private:
    void handler(const UInt32& msg, CanardRxTransfer*) override {
        Serial.println(msg.value);
    }
};

class AppCyphal : public ArduinoCyphal<> {
public:
    using ArduinoCyphal<>::ArduinoCyphal;

private:
    UInt32Sub* sub = nullptr;

    void setup_subscriptions() override {
        ArduinoCyphal<>::setup_subscriptions();
        sub = new UInt32Sub(shared_from_this());
    }
};
```

## Отправка Transfers

Message отправляется broadcast, transfer-ID ведется отдельно на subject:

```cpp
static CanardTransferID transfer_id = 0;

UInt32 msg{};
msg.value = 123;
cyphal->send_msg(&msg, 5000, &transfer_id);
```

Request требует remote node-ID:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;

static CanardTransferID transfer_id = 0;

EchoRequest request{};
fill_string(request.ping, "ping");
cyphal->send_request(&request, 101, &transfer_id, target_node_id);
```

Response берет metadata из входящего request:

```cpp
using EchoRequest = voltbro_echo_echo_service_Request_1_0;
using EchoResponse = voltbro_echo_echo_service_Response_1_0;

void on_echo_request(const EchoRequest& request, CanardRxTransfer* transfer) {
    EchoResponse response{};
    response.pong = request.ping;
    cyphal->send_response(&response, transfer);
}
```

## Примеры

- [Arduino examples](examples/Arduino/README_ru.md): минимальный message echo, минимальный service echo и полный embedded node.
- [Linux examples](examples/Linux/README_ru.md): SocketCAN peers, которые говорят с Arduino sketches.
- [STM32 HAL examples](examples/STM32HAL/README_ru.md): возврат сообщения через STM32G4 HAL.

## Работа с транспортом с ограничениями

`CyphalInterface` передаёт вызовы `process_canard_rx`, `process_canard_tx` и
`update_fdcan_status` провайдеру. У провайдера доступны следующие операции.

| Операция | Поведение |
| --- | --- |
| `process_canard_rx(bool all = true)` | Принимает CAN-кадры и передаёт собранные трансферы обработчикам подписок. При `all = false` читает не более одного кадра за вызов. Для многофреймового трансфера потребуется несколько вызовов. |
| `process_canard_tx(bool all = true)` | Обрабатывает очередь TX. При `all = false` обрабатывает не более одного элемента, включая просроченный. Если провайдер не может принять кадр, обработка прекращается. Кадры с неистёкшим сроком отправки остаются в очереди. |
| `update_fdcan_status()` | Обновляет состояние провайдера и при необходимости вызывает настроенный обработчик ошибок. Если провайдер не поддерживает проверку состояния оборудования, вызов ничего не делает. |
| `can_loop(bool no_tx = false)` | Обрабатывает RX и, если `no_tx` не задан или равен `false`, TX. G4CAN также обновляет состояние FDCAN. |
| Защищённый метод `accept_rx_frame(const CanardFrame&)` | Передаёт принятый CAN-кадр в libcanard для сборки трансфера и вызывает обработчик, когда трансфер собран. |

Чтобы ограничить число кадров за итерацию основного цикла, вызовите
`process_canard_rx(false)`, отправьте сообщения/ответы,
затем вызовите `process_canard_tx(false)` и `update_fdcan_status()`.
Даже один принятый кадр может завершить трансфер и вызвать обработчик.
Ограничение числа кадров не ограничивает время выполнения обработчика.

## Экспериментальный асинхронный API

Подключите [cyphal/async_api.hpp](cyphal/async_api.hpp). Расширение использует стандартную библиотеку C++17 и **динамическую память**. **В пакет Arduino оно не входит**.

```cpp
#include <cyphal/async_api.hpp>
#include <cyphal/providers/LinuxCAN.h>
#include <cyphal/allocators/o1/o1_allocator.h>
using namespace std::chrono_literals;

auto bus = CyphalAsync::create_heap<LinuxCAN, O1Allocator>(33, "vcan0", 256, DEFAULT_CONFIG);
bus->start_threads();

auto write = bus->write_register(9, "motor.gain", 1.25f, 100ms);

bus->read_register<float>(9, "motor.gain", 100ms).then(
    [](auto value, RequestStatus status) {
        if (value) {
            // do something with value
        }
        else {
            // process error
        }
    });
```

`CyphalAsync` наследует `CyphalInterface`. Выберите один режим работы. Два режима с фоновыми потоками доступны в Linux.

| Режим | Что вызывать | Где выполняются продолжения |
| --- | --- | --- |
| Ручной | `bus->loop()` в цикле | В вызывающем потоке после RX и TX |
| Автоматический | Один раз `bus->start_threads()` | В отдельном потоке |
| Внешний цикл событий (например ROS) | Один раз `bus->start_threads(50, AsyncDispatch::Manual)`, затем регулярно `bus->poll()` | В месте вызова `poll()` |

В Linux первый аргумент `start_threads` задаёт задержку TX в микросекундах. Запускайте и останавливайте потоки из одного управляющего потока. Вызванный из него `stop_all_threads()` дожидается завершения потоков, после чего можно сменить режим. Дедлайны продолжают идти во время остановки.

Для обычного сервиса используйте `bus->call_service(node, port, request, timeout)`. Если DSDL задаёт фиксированный порт, аргумент `port` можно опустить. Генератор определяет тип ответа автоматически. Для доступа к флагам `_mutable` и `persistent` передайте `RegisterAccessRequest` в `call_service()`. Методы `read_register` и `write_register` возвращают фактическое значение регистра и поддерживают `bool`, `float`, `int32_t`, `uint32_t`, `std::string`.

`future.get()` ждёт до дедлайна запроса и возвращает `std::optional<T>`. `wait_for()` ограничивает время ожидания. Также доступны `ready()`, `status()` и `cancel()`. В ручном режиме вызывайте `bus->loop()` до готовности результата. Если заблокировать этот же поток в `get()`, он не сможет отправить запрос и принять ответ.

На запрос можно назначить один обработчик `.then()` или использовать `co_await`, если доступен C++20. Обработчик принимает значение в `std::optional` и опциональный статус. Исключите одновременное уничтожение и возобновление корутины. Например, остановите диспетчер перед уничтожением приостановленной корутины. Тип задачи и её время жизни определяет приложение.

Для каждой пары «порт, узел» можно отправить до 32 запросов. Они выполняются по очереди. Время в очереди входит в таймаут. **Отмена не отзывает уже отправленный запрос.** После таймаута записи проверьте фактическое значение регистра, прежде чем повторять операцию.

`Busy` означает занятый порт, полную очередь или временно недоступный transfer ID. `TransportError` означает ошибку сериализации или постановки в TX. При уничтожении клиента незавершённые запросы получают `Cancelled`, оставшиеся обработчики отбрасываются. Если их нужно вызвать, вызовите `cancel()` и дайте диспетчеру обработать отмену до уничтожения клиента.

После таймаута или отмены отправленного запроса библиотека временно резервирует его transfer ID. Первый запоздалый ответ освобождает ID без повторного вызова обработчика. Если ответ потерян, резерв снимается через 2 с после исходного дедлайна при следующем обслуживании сессии. Пока счётчик указывает на занятый ID, запросы этой пары получают `Busy`. Нумерация продолжается без пропусков. После повторного использования ID протокол не позволяет отличить старый дубликат от нового ответа.

<details>
<summary>Больше примеров</summary>

В каждом примере используйте отдельный `bus`, созданный через `create_heap`, как выше. Режим выбирается в самом примере.

**Echo в ручном режиме**

Подключите `<voltbro/echo/echo_service_1_0.hpp>`. Сервис на узле 9 использует порт 101. Вызов `loop()` обслуживает и транспорт, и асинхронные запросы.

```cpp
voltbro_echo_echo_service_Request_1_0 request{};
std::memcpy(request.ping.value.elements, "ping", 4);
request.ping.value.count = 4;

auto echo = bus->call_service(9, 101, request, 100ms);
while (!echo.ready()) {
    bus->loop();
}
if (auto reply = echo.get()) {
    std::string pong(reinterpret_cast<const char*>(reply->pong.value.elements),
                     reply->pong.value.count);
}
```

**Ограничение времени ожидания и отмена**

Через 20 мс запрос всё ещё может выполняться. Если результат больше не нужен, отмените запрос явно. `cancel()` вернёт `false`, если запрос уже завершился.

```cpp
bus->start_threads();
auto gain = bus->read_register<float>(9, "motor.gain", 100ms);
if (gain.wait_for(20ms) == std::future_status::timeout) {
    gain.cancel();
}
auto status = gain.status();
auto value = gain.get();
```

**Чтение флагов регистра**

Пустое поле `value` означает чтение. Порт 384 для `uavcan.register.Access` берётся из DSDL. У отсутствующего регистра ответ содержит пустой вариант значения.

```cpp
bus->start_threads();
RegisterAccessRequest request{};
constexpr char name[] = "motor.gain";
request.name.name.count = sizeof(name) - 1;
std::memcpy(request.name.name.elements, name, request.name.name.count);

auto access = bus->call_service(9, request, 100ms);
if (auto reply = access.get(); reply && reply->value._tag_ != REGISTER_EMPTY_TAG) {
    bool writable = reply->_mutable;
    bool persistent = reply->persistent;
}
```

**Обработчик во внешнем цикле событий**

RX и TX работают в фоне. Вызывайте `on_tick` из таймера приложения. Обработчик выполнится в том же потоке, что и `on_tick`.

```cpp
bus->start_threads(50, AsyncDispatch::Manual);
bus->read_register<bool>(9, "motor.enabled", 100ms).then(
    [](std::optional<bool> enabled, RequestStatus status) {
        if (enabled.has_value()) {
            // *enabled can be false.
        }
    });
auto on_tick = [bus] { bus->poll(); };
```

**Последовательные запросы с co_await (C++20)**

Запустите `bus->start_threads()` перед вызовом функции. Здесь используется тип `Task` из [теста](tests/async/test.cpp). Сохраните возвращённый объект до завершения корутины. Второй запрос выполняется только после успешного чтения.

```cpp
Task update_gain(CyphalAsync& bus) {
    auto gain = co_await bus.read_register<float>(9, "motor.gain", 100ms);
    if (!gain) co_return;

    auto actual = co_await bus.write_register(9, "motor.gain", *gain + 0.1f, 100ms);
    if (actual) {
        // *actual is the value returned by the node.
    }
}
```

</details>
