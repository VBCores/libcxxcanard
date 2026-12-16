Example pairs
=============

Start one server and one client on the same CAN FD bus. The client
uses node 42 and the server uses node 2. Each client accepts the
interface name as its first argument.

.. list-table::
   :header-rows: 1

   * - Linux client
     - Server
     - What to expect
   * - ``simple_echo``
     - Linux ``echo_server``, Arduino or HAL ``simple_echo``
     - The same number comes back on 5001.
   * - ``service_echo``
     - Linux ``echo_server`` or Arduino ``service_echo``
     - Service 101 returns the input string.
   * - ``full_example``
     - Arduino ``full_example``
     - Telemetry, service reply and two register results.

See :doc:`linux` for a hardware-free test or :doc:`arduino` for
the board setup. Run one client at a time.

Full example
------------

Use a test board where changing ``control.gain`` is appropriate. Start
the Arduino ``full_example`` sketch with ``telemetry.enabled`` set to
true, then run ``./build/linux/full_example can0``. Expect
``full_example ok``.

The client sends 777 on subject 5000 and waits for telemetry on
5001 and 5100. The value on 5001 is periodic telemetry. To verify
the original 777, the client reads ``natural32.last``. It also
calls Echo and sets ``control.gain`` to 2.0.

.. literalinclude:: ../examples/Linux/full_example.cpp
   :language: cpp

The server's :doc:`register callbacks <registers>` and periodic
publisher share the same settings. The publisher uses a separate
transfer ID for each subject.

.. literalinclude:: ../examples/Arduino/full_example/full_example.ino
   :start-at: class FullExampleCyphal
   :end-before: CanFD canfd
   :language: cpp
