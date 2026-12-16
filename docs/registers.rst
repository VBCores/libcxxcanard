Read and expose registers
=========================

A register is a named value on a node. Read it to inspect a setting
or write it to request a change. The following examples use node 2
running the Arduino ``full_example`` sketch.

Read and write
--------------

Use a :doc:`background client <async>` with ``bus->start_threads()``.
The value returned by a write is the actual value reported by the
server. A server may restrict the range of a setting.

.. code-block:: cpp

   auto gain = bus->write_register(2, "control.gain", 2.0F, 500ms);
   auto last = bus->read_register<uint32_t>(2, "natural32.last", 500ms);
   if (auto actual = gain.get()) std::cout << "Gain " << *actual << '\n';
   if (auto sample = last.get()) std::cout << "Last sample " << *sample << '\n';

Use the exact type exposed by the remote node.

.. list-table::
   :header-rows: 1

   * - Register value
     - C++ type
     - Example write value
   * - Bit
     - ``bool``
     - ``false``
   * - Real32
     - ``float``
     - ``2.0F``
   * - Integer32
     - ``int32_t``
     - ``int32_t{-3}``
   * - Natural32
     - ``uint32_t``
     - ``uint32_t{42}``
   * - String
     - ``std::string``
     - ``"demo"``

Names must contain 1 to 255 bytes without embedded NUL. String values
can contain up to 256 bytes. An empty optional means the operation
failed. Check ``status()`` to distinguish a timeout from an
``InvalidResponse`` such as a missing register, a mismatched type, a
non-scalar array or a write to a read-only register.

Inspect permissions
-------------------

For the full Access response, leave the value empty to read the
register. The fixed service ID is selected automatically.

.. code-block:: cpp

   RegisterAccessRequest request{};
   constexpr char name[] = "control.gain";
   request.name.name.count = sizeof(name) - 1;
   std::memcpy(request.name.name.elements, name, request.name.name.count);
   auto reply = bus->call_service(2, request, 500ms).get();
   if (reply && reply->value._tag_ != REGISTER_EMPTY_TAG) {
       std::cout << "Writable " << reply->_mutable << '\n';
       std::cout << "Persistent " << reply->persistent << '\n';
   }

Serve registers on Arduino
--------------------------

The full sketch keeps three values in RAM. Each callback receives the
requested value, the value to return and the response flags. For a
read, the input is empty. The parse helpers leave the current value
alone in that case. Always fill the output, including after a write.

.. literalinclude:: ../examples/Arduino/full_example/full_example.ino
   :start-at: bool telemetry_enabled
   :end-at: uint32_t last_natural32
   :language: cpp

.. literalinclude:: ../examples/Arduino/full_example/full_example.ino
   :start-at: std::array<RegisterDefinition
   :end-before: class Natural32Sub
   :language: cpp

Pass ``make_registers()`` to ``ArduinoCyphal<3>``. Set ``_mutable`` for
writable registers and ``persistent`` only if your application saves
the value across restarts. The read-only callback ignores writes.

With a standalone ``CyphalInterface``, include
``<cyphal/node/registers_utils.hpp>`` and keep a
``RegistersHandler<3> handler(make_registers(), bus);`` alive while
serving requests. For a callback-based client on Arduino,
``RegistersProxy`` offers ``request_real32_value`` and
``request_natural32_value``. Derive from it and implement
``handle_float32`` and ``handle_natural32`` to receive the values.
