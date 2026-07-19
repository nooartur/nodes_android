#!/bin/sh
set -eu

cxx="${CXX:-c++}"

"$cxx" -std=c++17 \
  bluetooth_seed.cpp \
  crypto_envelope.cpp \
  crypto_state.cpp \
  lan_seed.cpp \
  local_credential.cpp \
  mail_service.cpp \
  NodeController.cpp \
  nodes.cpp \
  node_backup_service.cpp \
  relay.cpp \
  routemanager.cpp \
  seed.cpp \
  -o node -pthread -lcrypto
