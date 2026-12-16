libcxxcanard
============

Use C++17 to send Cyphal messages over CAN FD, answer service requests
and change settings on a remote node. You can try the first two programs
on Linux without a CAN adapter.

.. code-block:: cpp

   auto gain = bus->read_register<float>(2, "control.gain", 500ms);
   if (auto value = gain.get()) {
       std::cout << "Gain = " << *value << '\n';
   }

This example uses a running :doc:`CyphalAsync client <async>` and a node
that exposes a floating-point register. For a first exchange without a
register server, start with :doc:`linux`.

Choose a starting point
-----------------------

* **Linux** — :doc:`run two peers on a virtual bus <linux>`.
* **STM32** — :doc:`run an Arduino sketch or integrate with HAL <arduino>`.
* **Existing CMake project** — :doc:`add the library and your data types <dsdl>`.
* **Existing node** — :doc:`publish and subscribe <messages>`,
  :doc:`call a service <services>` or :doc:`work with registers <registers>`.

.. toctree::
   :caption: Getting started
   :maxdepth: 1

   installation
   linux
   arduino
   dsdl

.. toctree::
   :caption: Using the API
   :maxdepth: 1

   messages
   services
   async
   registers
   examples
   api

.. toctree::
   :maxdepth: 1

   reference
