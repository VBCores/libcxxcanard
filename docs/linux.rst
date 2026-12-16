First exchange on Linux
=======================

:doc:`Build the examples <installation>` and run the commands below from
the library directory. Each program takes a SocketCAN interface name.
A virtual CAN interface connects processes on the same host.

1. Prepare the bus
------------------

Skip this step if ``vcan0`` already exists and is up. To create a
temporary interface, use the Linux ``iproute2`` tools.

.. code-block:: bash

   sudo modprobe vcan
   sudo ip link add dev vcan0 type vcan
   sudo ip link set vcan0 up
   ip link show vcan0

2. Start the server
-------------------

In the first terminal run the following command and leave it running.

.. code-block:: bash

   ./build/linux/echo_server vcan0

Node 2 answers messages and service requests. This is the entire server.

.. literalinclude:: ../examples/Linux/echo_server.cpp
   :language: cpp

3. Send a message and call a service
------------------------------------

In another terminal, run one client at a time. Both use node 42.

.. code-block:: bash

   ./build/linux/simple_echo vcan0
   ./build/linux/service_echo vcan0

Expect ``simple_echo ok`` with a number, then ``Echo returned service hil``.
The first program sends a number on subject 5000 and checks the value
received on 5001. The second sends a request directly to node 2 on
service 101. Stop the server with Ctrl+C.

If the client times out, check that the server is running on the same
interface. The clients default to ``vcan1.3`` when you omit the argument.
Use ``candump vcan0`` from can-utils to watch traffic. On a physical
bus use a CAN FD interface with matching nominal and data bit rates,
and give every running node a distinct ID.

See :doc:`messages` for manual polling and :doc:`services` for the client.
