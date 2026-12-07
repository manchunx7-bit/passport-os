#pragma once

#include "companion_auth_port.h"

#include <algorithm>
#include <stddef.h>
#include <stdint.h>

void mock_auth_seed(uint64_t seed);
void mock_auth_fail_save(bool fail);
void mock_auth_wipe_store();
bool mock_auth_has_store();
void mock_sha256(const uint8_t *data, size_t len, uint8_t out[32]);
