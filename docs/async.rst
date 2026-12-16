Asynchronous requests
=====================

``CyphalAsync`` supports the same message and subscription calls as
``CyphalInterface``. Add ``<cyphal/async_api.hpp>`` to use futures and
callbacks with C++17, or coroutines with C++20. This optional API uses
dynamic memory and is excluded from the Arduino package.

Create a client
---------------

.. code-block:: cpp

   #include <cyphal/allocators/sys/sys_allocator.h>
   #include <cyphal/async_api.hpp>
   #include <cyphal/providers/LinuxCAN.h>
   #include <iostream>

   using namespace std::chrono_literals;

   auto make_client() {
       return CyphalAsync::create_heap<LinuxCAN, SystemAllocator>(
           42, "vcan0", 64, DEFAULT_CONFIG);
   }

Choose one mode for the client. Each snippet starts inside a function
with ``auto bus = make_client();``. The register examples assume node 2
runs the :doc:`full sketch <arduino>` on the selected interface.

Background processing on Linux
------------------------------

.. code-block:: cpp

   bus->start_threads();
   auto pending = bus->read_register<float>(2, "control.gain", 500ms);
   if (pending.wait_for(20ms) == std::future_status::timeout) {
       std::cout << "Still waiting\n";
   }
   if (auto actual = pending.get()) {
       std::cout << *actual << '\n';
   }
   bus->stop_all_threads();

``wait_for`` limits just this wait. ``get()`` waits for completion
or the request deadline and returns ``std::optional<T>``. Call
``status()`` for the :ref:`outcome <request-status>`. Use ``cancel()``
if the result is no longer needed. Cancellation cannot recall a write
that has already left the client.

Manual loop
-----------

.. code-block:: cpp

   auto pending = bus->read_register<float>(2, "control.gain", 500ms);
   while (!pending.ready()) {
       bus->loop();
   }
   auto gain = pending.get();

Here ``loop()`` handles communication and callbacks. A blocking
``get()`` before the loop would prevent this thread from sending
the request and receiving its reply.

Application timer on Linux
--------------------------

If an application such as a ROS node owns the event loop, let the
background threads handle CAN and dispatch results from your timer.

.. code-block:: cpp

   bus->start_threads(50, AsyncDispatch::Manual);
   bus->read_register<bool>(2, "telemetry.enabled", 500ms).then(
       [](std::optional<bool> enabled, RequestStatus status) {
           if (enabled.has_value()) {
               std::cout << (*enabled ? "on" : "off") << '\n';
           } else if (status == RequestStatus::Timeout) {
               std::cerr << "No response\n";
           }
       });
   auto on_timer = [bus] { bus->poll(); };

Schedule ``on_timer`` regularly, for example every millisecond. The
first argument to ``start_threads`` is the TX delay in microseconds.
``poll()`` runs completion callbacks on the calling thread. With
``start_threads()`` in automatic mode, a dedicated thread runs them.
Ordinary message subscriptions still run on the receive thread.

C++20 coroutines
----------------

Inside a coroutine that returns your application's task type, you can
wait for one result before starting the next request.

.. code-block:: cpp

   auto gain = co_await bus->read_register<float>(2, "control.gain", 500ms);
   if (!gain) co_return;
   auto actual = co_await bus->write_register(2, "control.gain", *gain + 0.1F, 500ms);

The coroutine resumes on the thread that dispatches the result.
Attach one continuation per request, either ``.then()`` or ``co_await``.
Keep the coroutine alive until it finishes. Stop the dispatcher before
destroying a suspended coroutine.

Deadlines and shutdown
----------------------

Requests to the same node and service run in order. Up to 32 can be
outstanding for each pair. The timeout includes time spent in the queue.
Other services and nodes can progress independently.

After a timeout, a late reply releases its ID without a second callback.
A lost reply can delay reuse until two seconds after the original
deadline. If you see ``Busy``, back off before retrying. Read back a
timed-out write before deciding whether to repeat it.

Start and stop workers from the same control thread. To receive
cancellation callbacks, cancel outstanding requests and dispatch them
before destroying the client. Destruction discards undispatched callbacks.
