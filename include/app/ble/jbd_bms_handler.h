#pragma once

#include <stdint.h>

namespace app {

struct JbdBmsData {
    int capacity_percent = 0;
};

// Start the NimBLE Client to scan and connect to the JBD BMS
void setup_bms_service();

// Get the latest processed BMS data
const JbdBmsData& get_jbd_bms_data();

}  // namespace app