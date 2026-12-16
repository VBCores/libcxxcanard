Call and answer services
========================

A service call addresses one node. The server and client agree on the
service ID and the request and response types. These examples use Echo
on service 101 of node 2.

Client
------

Start the :doc:`Linux server <linux>` or the Arduino ``service_echo``
sketch. This C++17 client starts background processing, sends a request
and waits up to five seconds for its reply.

.. literalinclude:: ../examples/Linux/service_echo.cpp
   :language: cpp

``call_service`` returns a future immediately. You can do other work
before calling ``get()``. On success, the optional contains the response,
even if the string inside it is empty. Cyphal strings carry a byte count.
Use it when constructing a string and check the capacity before copying
user input.

If the service has a fixed ID, omit the port argument. For example,
to ask node 2 for its name, include ``<uavcan/node/GetInfo_1_0.hpp>``
and use a running ``CyphalAsync`` client.

.. code-block:: cpp

   uavcan_node_GetInfo_Request_1_0 request{};
   auto info = bus->call_service(2, request, 1s).get();
   if (info) {
       std::cout.write(reinterpret_cast<const char*>(info->name.elements),
                       info->name.count);
   }

Server
------

Subscribe to requests and pass the incoming transfer to
``send_response``. This sends the response to the original caller.
Here ``cyphal`` is the sketch's node.

.. literalinclude:: ../examples/Arduino/service_echo/service_echo.ino
   :start-at: void echo_service_handler
   :end-before: void setup
   :language: cpp

.. literalinclude:: ../examples/Arduino/service_echo/service_echo.ino
   :start-at: cyphal->subscribe
   :end-at: cyphal->subscribe
   :language: cpp

Client without futures
----------------------

On Arduino or with ``CyphalInterface``, subscribe to responses before
sending the first request. For example, with ``EchoRequest`` and
``EchoResponse`` from the Linux server, send one request at a time.

.. code-block:: cpp

   CanardTransferID next_id = 0;
   const auto expected = next_id;
   bus->subscribe(101, CanardTransferKindResponse,
       [expected](const EchoResponse& response, CanardRxTransfer* transfer) {
           if (transfer->metadata.remote_node_id == 2 &&
               transfer->metadata.transfer_id == expected) {
               std::cout << response.pong.value.count << " bytes received\n";
           }
       });
   EchoRequest request{};
   request.ping.value.elements[0] = 'A';
   request.ping.value.count = 1;
   if (!bus->try_send_request(&request, 101, &next_id, 2)) {
       std::cerr << "Could not queue Echo\n";
   }

Keep servicing the bus and enforce a response deadline in your
application. Use one counter per service ID and destination. The
five-bit ID wraps after 31. ``try_send_request`` advances it only on
successful enqueue. ``send_request`` is the alternative when you rely
on the configured error handling. The optional integer timeout on
these functions limits transmission time in microseconds.

Choose one response handler per service port. A manual subscription
on the same port prevents ``CyphalAsync`` from handling the reply.
