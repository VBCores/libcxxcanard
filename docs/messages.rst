Publish and subscribe
=====================

A subject carries one type of message. Any number of nodes can listen.
Use separate subject IDs for the outgoing value and its echo so the
server never echoes its own messages.

Subscribe before sending
------------------------

Here is the client from :doc:`linux`. Node 42 subscribes to 5001, sends
a number on 5000 and checks that the same number comes back within five
seconds.

.. literalinclude:: ../examples/Linux/simple_echo.cpp
   :language: cpp

Keep one ``CanardTransferID`` counter per outgoing subject. Start at
zero and pass the same counter on every send. ``send_msg`` advances it.
A send queues a message. Keep servicing the bus until it has gone out.

Inside a callback
-----------------

The first argument selects the message type. The second gives you
metadata, including the sender. Copy anything you will need later.
The references and transfer pointer are valid during the callback.

.. code-block:: cpp

   bus->subscribe(5001, [](const UInt32& msg, CanardRxTransfer* transfer) {
       if (transfer->metadata.remote_node_id == 2) {
           std::cout << msg.value << '\n';
       }
   });

Register one handler per subject. To accept multiple senders, use the
node ID inside that handler. If you prefer a class, derive from
``AbstractSubscription<T>`` and keep the object alive while listening.

.. literalinclude:: ../examples/Arduino/full_example/full_example.ino
   :start-at: class Natural32Sub
   :end-before: class EchoMsgSub
   :language: cpp

This sketch stores the last number in ``last_natural32`` for a
:doc:`read-only register <registers>`.

Choose how to run
-----------------

* Call ``bus->loop()`` repeatedly for a single-threaded application.
  Your callbacks run during the call.
* On Linux, ``bus->start_threads()`` runs receive and transmit work in
  the background. Set up subscriptions first. Protect data shared with
  the receive thread and call ``bus->stop_all_threads()`` before
  destroying objects used by callbacks.

For a bounded pass through a manual loop, handle at most one incoming
frame and one outgoing queue entry per iteration.

.. code-block:: cpp

   bus->process_canard_rx(false);
   bus->process_canard_tx(false);
   bus->update_fdcan_status();

A message can span several frames. A frame limit still allows a handler
to run to completion. On Linux an idle receive can wait up to 50 ms.
For an async client, also :doc:`dispatch completions <async>`.
