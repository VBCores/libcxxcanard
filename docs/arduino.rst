Arduino and STM32 HAL
=====================

Message echo on VBCore G4
-------------------------

After :doc:`installation`, compile the sketch from the library root.

.. code-block:: bash

   arduino-cli compile -b STMicroelectronics:stm32:GenG4:pnum=GENERIC_G474RETX --library "$PWD" examples/Arduino/simple_echo

The sketch uses node 2. Make sure that ID is free on your bus. After
loading the sketch, run ``./build/linux/simple_echo can0`` on a
:doc:`Linux host <linux>` connected to the same CAN FD bus. Replace
``can0`` with your interface name. The serial monitor at 115200 baud
should show the number the client sent.

.. literalinclude:: ../examples/Arduino/simple_echo/simple_echo.ino
   :language: cpp

Create the node with ``make_cyphal``, register the callback and call
``begin()`` once. Call ``cyphal_loop()`` frequently. Long delays in
``loop()`` delay replies and heartbeat messages.

Extending the sketch
--------------------

* Use ``service_echo`` to :doc:`answer requests <services>`.
* Use ``ArduinoCyphal<N>`` for :doc:`N registers <registers>`.
* In a derived class, override ``setup_subscriptions()`` for additional
  subscriptions. Call the base implementation first.
* Override ``in_loop_reporting(uint32_t now_ms)`` for periodic messages.
  The :doc:`full example <examples>` publishes once per second.

STM32 HAL without Arduino
-------------------------

In a C++17 project with ``STM32G4`` defined and HAL FDCAN enabled,
add the library and :doc:`generate the DSDL types <dsdl>`. Omit the
Linux thread dependency. Configure CAN FD, route extended frames to
RX FIFO 0 and start FDCAN before calling ``run_echo``. Pass the
FDCAN handle and a ``UtilityConfig`` with a monotonic microsecond
clock and your error handler. This example uses heap allocation and
runs continuously.

.. literalinclude:: ../examples/STM32HAL/simple_echo.cpp
   :language: cpp
