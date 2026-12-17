// Copyright Max Harris

#include "PCGUtilsPCGExInterop.h"

#include "Painters/PCGPainterExNoise.h"
#include "Selectors/PCGSelectorExByFilters.h"

void FPCGUtilsPCGExInteropModule::StartupModule()
{
	// A PCGEx filter wired onto a Selector, Voxel, DynMesh or GC selector pin gets SelectorEx | By Filters inserted.
	PCGSelectorExByFilters::RegisterConversions();
	// A PCGEx Noise3D wired onto a Painter (or DynMesh vertex value) pin gets PainterEx | Noise inserted.
	PCGPainterExNoise::RegisterConversions();
}

void FPCGUtilsPCGExInteropModule::ShutdownModule()
{
	PCGPainterExNoise::UnregisterConversions();
	PCGSelectorExByFilters::UnregisterConversions();
}

IMPLEMENT_MODULE(FPCGUtilsPCGExInteropModule, PCGKitchenPCGExInterop)
