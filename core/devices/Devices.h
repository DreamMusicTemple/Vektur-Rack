#pragma once
#include "vektur/Registry.h"

namespace vektur {
void registerIoDevices(Registry&);
void registerSourceDevices(Registry&);
void registerUtilityDevices(Registry&);
void registerDynamicsDevices(Registry&);
void registerEffectDevices(Registry&);
void registerInstrumentDevices(Registry&);
void registerModulationDevices(Registry&);
void registerPlayerDevices(Registry&);
void registerSynthDevices(Registry&);
void registerModelDevices(Registry&);
void registerSampleDevices(Registry&);
void registerRackDevices(Registry&);
void registerSpaceDevices(Registry&);
void registerConsoleDevices(Registry&);
const char* sketchName(int sound);
std::unique_ptr<Processor> makeImpact();
std::unique_ptr<Processor> makeVortex();
std::unique_ptr<Processor> makeHexaFm();
std::unique_ptr<Processor> makeResonator();
}  // namespace vektur
