"""custom-machines (mods/custom-machines/cm.h): where the clients find the host, and the host its clients.

- TABLE: the main CPU's client table (4 pointers), in the mod area; a client's cm_register writes it at boot.
- ENGINES: the clients' engine blobs on the voice CPU, each starting with a cm_engine_t ('CMEN'); a client not in
  the build leaves its place zeroed and the host skips it.
"""

import engine_layout
import modarea_layout

TABLE_OFF = 0x2E000
TABLE = modarea_layout.RAM + TABLE_OFF
TABLE_SIZE = 0x10
ENGINE_CLIENTS = {"sampler": 0x4000, "riser": 0x20600}     # offsets in the engine area
ENGINES = [engine_layout.RAM + off for off in ENGINE_CLIENTS.values()]
