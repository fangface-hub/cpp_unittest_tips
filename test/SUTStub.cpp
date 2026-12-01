// Stub method bodies. useReal forwards to the real implementation, which is
// compiled separately in SUTReal.cpp.
#include "SUTStub.h"

// The header ends with "#define SUT SUTStub"; this file needs the real name.
#undef SUT

int SUTStub::Calc(const Dataset& data) {
  auto& c = configMap[Method::Calc];
  return c.useReal ? SUT::Calc(data) : c.value.i;
}

int SUTStub::Process(const Dataset& data) {
  auto& c = configMap[Method::Process];
  return c.useReal ? SUT::Process(data) : c.value.i;
}
