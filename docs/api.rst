API quick reference
===================

Create a node
-------------

* ``CyphalInterface::create_heap<Provider, Allocator>(id, handle, capacity, config)``
  returns a shared pointer. For Linux, use ``LinuxCAN``, the interface
  name and ``DEFAULT_CONFIG``. Capacity is the transmit queue size in frames.
* ``CyphalInterface::create_bss<Provider, Allocator>(buffer, id, handle, capacity, config)``
  constructs the node in caller-owned storage. Keep the aligned buffer
  alive for the lifetime of the node. This returns a raw pointer.
* ``CyphalAsync::create_heap`` accepts the same arguments and adds
  :doc:`async requests <async>`.
* ``make_cyphal<ArduinoCyphal<>>(handle, id, name)`` creates an
  :doc:`Arduino node <arduino>`. Call ``begin()`` once.
* ``UtilityConfig(clock, error_handler)`` takes a function returning
  microseconds as ``uint64_t`` and a function with no arguments.
  ``SystemAllocator`` uses the system heap. ``O1Allocator`` is an
  alternative for a fixed memory pool.

Communicate
-----------

.. list-table::
   :header-rows: 1
   :widths: 50 50

   * - Call
     - Use
   * - ``subscribe(subject, callback)``
     - Receive :doc:`messages`.
   * - ``send_msg(&message, subject, &id)``
     - Publish a message.
   * - ``subscribe(port, kind, callback)``
     - Receive requests or responses.
   * - ``send_response(&reply, transfer)``
     - Answer the current :doc:`service request <services>`.
   * - ``send_request(&request, port, &id, node)``
     - Queue a request for a manual response handler.
   * - ``try_send_request(&request, port, &id, node)``
     - Check whether the request was queued.
   * - ``call_service(node, port, request, timeout)``
     - Get a future. Omit the port for fixed-ID services.
   * - ``read_register<T>(node, name, timeout)``
     - Read a :doc:`typed value <registers>`.
   * - ``write_register(node, name, value, timeout)``
     - Request a change and read back the reported value.

Run the node
------------

Use ``loop()`` in a manual application, ``cyphal_loop()`` in an
Arduino sketch or ``start_threads()`` on Linux. For a timer-driven
application, see :doc:`async`. Before shutdown, ``has_unsent_frames()``
tells you whether local transmissions remain queued. An empty queue
does not confirm that a peer received them.

.. _request-status:

RequestStatus
-------------

.. list-table::
   :header-rows: 1

   * - Status
     - Meaning
   * - ``Pending``
     - The request is queued or awaiting a reply.
   * - ``Success``
     - The result is available through ``get()``.
   * - ``Timeout``
     - The request deadline expired.
   * - ``Cancelled``
     - The request was cancelled or the client was destroyed.
   * - ``Busy``
     - The port is occupied, the queue is full or the next ID is temporarily unavailable.
   * - ``TransportError``
     - The request could not be serialized or queued for transmission.
   * - ``InvalidArgument``
     - Check the node, port, service type, register name and string length.
   * - ``InvalidResponse``
     - Check the register type, element count and write permission.
