#pragma once

namespace controlPhysics {
constexpr unsigned rigidSceneFlags = 0x375AF;
// OR mask in the DX11 main-scene initializer. PhysX 3.4.2 uses bit 20 for enhanced determinism.
constexpr unsigned char stockRigidSceneFlags[] = {0x81, 0x4D, 0xF8, 0x01, 0x50, 0x00, 0x00};
constexpr unsigned char enhancedRigidSceneFlags[] = {0x81, 0x4D, 0xF8, 0x01, 0x50, 0x10, 0x00};
}
