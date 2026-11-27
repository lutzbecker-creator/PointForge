#pragma once
#include <pc_core_export.h>
#include <pc/core/PointCloudChunk.h>

namespace pc::core {

// Drei sich ueberlappende Demo-Standpunkte (Boden und Wand), je 100000 Punkte.
PC_CORE_EXPORT PointCloudChunk makeDemoChunk();

}  // namespace pc::core
