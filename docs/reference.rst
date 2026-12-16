API Reference
=============

This reference lists the public C++ declarations and their contracts.
For examples, see the :doc:`api` or start with :doc:`linux`.

.. contents:: On this page
   :local:
   :depth: 2

Node and transport
------------------

.. doxygenstruct:: UtilityConfig
   :members:

.. doxygenvariable:: DEFAULT_CONFIG

.. doxygenvariable:: DEFAULT_TIMEOUT_MICROS

.. doxygenvariable:: CAN_TX_DELAY_US

.. doxygenclass:: CyphalInterface
   :members: create_heap, create_bss, is_up, get_utilities, loop, start_threads, stop_all_threads, process_canard_rx, process_canard_tx, update_fdcan_status, queue_size, has_unsent_frames, process_tx_once, clear_queue, halt, reset, subscribe, has_subscription, send_msg, send_request, try_send_request, send_response

.. doxygenfunction:: make_cyphal

Providers and allocators
~~~~~~~~~~~~~~~~~~~~~~~~

.. doxygenclass:: LinuxCAN

.. doxygenclass:: G4CAN

.. doxygenclass:: SystemAllocator

.. doxygenclass:: O1Allocator
   :members:

Subscriptions
-------------

.. doxygentypedef:: InterfacePtr

.. doxygenclass:: AbstractSubscription
   :members:

Async services and registers
----------------------------

.. doxygenenum:: AsyncDispatch

.. doxygenenum:: RequestStatus

.. doxygenclass:: CyphalAsync
   :members:

.. doxygenclass:: CyphalFuture
   :members:

Register servers and clients
----------------------------

.. doxygentypedef:: RegisterAccessRequest

.. doxygentypedef:: RegisterAccessResponse

.. doxygentypedef:: RegisterListRequest

.. doxygentypedef:: RegisterListResponse

.. doxygentypedef:: RegisterCallback

.. doxygentypedef:: RegisterDefinition

.. doxygenstruct:: StaticRegisters
   :members:

.. doxygenclass:: RegistersHandler
   :members:

.. doxygenclass:: RegistersProxy
   :members:

Register values
~~~~~~~~~~~~~~~

.. doxygenfunction:: parse_register_bit

.. doxygenfunction:: parse_register_real32

.. doxygenfunction:: parse_register_integer32

.. doxygenfunction:: parse_register_natural32

.. doxygenfunction:: fill_register_bit

.. doxygenfunction:: fill_register_real32

.. doxygenfunction:: fill_register_integer32

.. doxygenfunction:: fill_register_natural32

.. doxygenfunction:: fill_register_string

STM32 and Arduino
-----------------

.. doxygenclass:: EmbeddedCyphal
   :members:

.. doxygenclass:: ArduinoCyphal
   :members:
