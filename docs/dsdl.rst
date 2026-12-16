CMake and data types
====================

For a standalone application, place ``libcxxcanard/`` and
``cyphal_types/`` from :doc:`installation` next to ``main.cpp``.
Copy the :doc:`Echo server <linux>` into ``main.cpp`` to try the
following ``CMakeLists.txt``.

.. code-block:: cmake

   cmake_minimum_required(VERSION 3.15)
   project(my_node LANGUAGES C CXX)
   find_package(Threads REQUIRED)
   add_subdirectory(libcxxcanard)
   include(libcxxcanard/examples/cyphal_types.cmake)

   add_executable(my_node main.cpp)
   target_compile_features(my_node PRIVATE cxx_std_17)
   target_link_libraries(my_node PRIVATE libcxxcanard Threads::Threads)
   target_include_directories(my_node PRIVATE libcxxcanard libcxxcanard/libs)
   cyphal_add_dsdl_types(my_node
       TYPE_REPOS
           ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/public_regulated_data_types
           ${CMAKE_CURRENT_SOURCE_DIR}/cyphal_types/voltbro
   )

.. code-block:: bash

   cmake -S . -B build
   cmake --build build -j
   ./build/my_node vcan0

Choosing a type
---------------

Include the generated ``.hpp`` for each data type you use. For example,
``uavcan.primitive.scalar.Natural32.1.0`` gives you a scalar with a
``value`` field.

.. code-block:: cpp

   #include <uavcan/primitive/scalar/Natural32_1_0.hpp>
   using Counter = uavcan_primitive_scalar_Natural32_1_0;
   Counter count{42};

For common types, ``#include <cyphal_common_types.hpp>`` gives you
``UInt32``, ``Float32`` and ``CyphalString``. Use ``CyphalString`` on
Arduino to avoid confusion with Arduino's own ``String``.

A service header gives you a request and a response. For example,
``voltbro/echo/echo_service_1_0.hpp`` defines
``voltbro_echo_echo_service_Request_1_0`` and
``voltbro_echo_echo_service_Response_1_0``.

To add your own types, append the directory containing your namespace
to ``TYPE_REPOS``. For ``my_types/acme/Temperature.1.0.dsdl``, pass
``my_types``. Rebuild and include ``<acme/Temperature_1_0.hpp>``.
Ensure both ends of a connection agree on the type, version and port.
