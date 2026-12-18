// Selected static Flipper Sub-GHz protocols (GPL-3.0; see LICENSE-GPL-3.0.txt).
// Dynamic/rolling-code, keystore, raw and bin RAW protocols are intentionally
// excluded: RF-Lab does not clone/replay rolling codes (docs/02-plan.md §3.4).
#include "registry.h"

#include "protocols/ansonic.h"
#include "protocols/bett.h"
#include "protocols/came.h"
#include "protocols/came_twee.h"
#include "protocols/chamberlain_code.h"
#include "protocols/clemsa.h"
#include "protocols/doitrand.h"
#include "protocols/dooya.h"
#include "protocols/elplast.h"
#include "protocols/feron.h"
#include "protocols/gangqi.h"
#include "protocols/gate_tx.h"
#include "protocols/hollarm.h"
#include "protocols/holtek.h"
#include "protocols/holtek_ht12x.h"
#include "protocols/honeywell_wdb.h"
#include "protocols/hormann.h"
#include "protocols/intertechno_v3.h"
#include "protocols/legrand.h"
#include "protocols/linear.h"
#include "protocols/linear_delta3.h"
#include "protocols/magellan.h"
#include "protocols/marantec.h"
#include "protocols/marantec24.h"
#include "protocols/mastercode.h"
#include "protocols/megacode.h"
#include "protocols/nero_radio.h"
#include "protocols/nero_sketch.h"
#include "protocols/nice_flo.h"
#include "protocols/phoenix_v2.h"
#include "protocols/princeton.h"
#include "protocols/roger.h"
#include "protocols/smc5326.h"

const SubGhzProtocol* const divf_protocol_items[] = {
    &subghz_protocol_ansonic,
    &subghz_protocol_bett,
    &subghz_protocol_came,
    &subghz_protocol_came_twee,
    &subghz_protocol_chamb_code,
    &subghz_protocol_clemsa,
    &subghz_protocol_doitrand,
    &subghz_protocol_dooya,
    &subghz_protocol_elplast,
    &subghz_protocol_feron,
    &subghz_protocol_gangqi,
    &subghz_protocol_gate_tx,
    &subghz_protocol_hollarm,
    &subghz_protocol_holtek,
    &subghz_protocol_holtek_th12x,
    &subghz_protocol_honeywell_wdb,
    &subghz_protocol_hormann,
    &subghz_protocol_intertechno_v3,
    &subghz_protocol_legrand,
    &subghz_protocol_linear,
    &subghz_protocol_linear_delta3,
    &subghz_protocol_magellan,
    &subghz_protocol_marantec,
    &subghz_protocol_marantec24,
    &subghz_protocol_mastercode,
    &subghz_protocol_megacode,
    &subghz_protocol_nero_radio,
    &subghz_protocol_nero_sketch,
    &subghz_protocol_nice_flo,
    &subghz_protocol_phoenix_v2,
    &subghz_protocol_princeton,
    &subghz_protocol_roger,
    &subghz_protocol_smc5326,
};

const SubGhzProtocolRegistry divf_protocol_registry = {
    .items = divf_protocol_items,
    .size = sizeof(divf_protocol_items) / sizeof(divf_protocol_items[0])};
