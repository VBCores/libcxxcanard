Installation
============

Linux
-----

You need CMake 3.15 or later, a C++17 compiler and either ``nnvg``
or ``uv``. If you use ``uv``, allow network access on the first build.
The examples use the public Cyphal types and Voltbro Echo.

.. code-block:: bash

   git clone https://github.com/VBCores/libcxxcanard.git
   git clone https://github.com/OpenCyphal/public_regulated_data_types.git cyphal_types/public_regulated_data_types
   git clone https://github.com/voltbro/cyphal-types.git cyphal_types/voltbro
   cd libcxxcanard
   cmake -S examples/Linux -B build/linux -DDSDL_DIR="$PWD/../cyphal_types"
   cmake --build build/linux -j

If you already have the types, point ``DSDL_DIR`` at their parent
directory. The example expects ``public_regulated_data_types/uavcan/``
and ``voltbro/voltbro/`` inside that directory.

Continue with :doc:`linux`. For a standalone application, see :doc:`dsdl`.

STM32 Arduino
-------------

Install the STM32duino board package and ``VBCoreG4_arduino_system``
for the VBCore G4 sketches. In Arduino IDE, install the library in
your sketchbook's ``libraries`` directory. With Arduino CLI you can
point directly at the checkout using ``--library``. The sketches use
the bundled types. See :doc:`arduino` for a compile command.
