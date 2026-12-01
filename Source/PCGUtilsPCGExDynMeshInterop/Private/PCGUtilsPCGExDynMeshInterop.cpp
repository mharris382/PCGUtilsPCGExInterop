// Copyright Max Harris

#include "PCGUtilsPCGExDynMeshInterop.h"

#include "Selectors/PCGSelectorExByFilters.h"

void FPCGUtilsPCGExDynMeshInteropModule::StartupModule()
{
	// A PCGEx filter wired onto a Voxel, DynMesh or GC selector pin gets SelectorEx | By Filters inserted.
	PCGSelectorExByFilters::RegisterConversions();
}

void FPCGUtilsPCGExDynMeshInteropModule::ShutdownModule()
{
	PCGSelectorExByFilters::UnregisterConversions();
}

IMPLEMENT_MODULE(FPCGUtilsPCGExDynMeshInteropModule, PCGUtilsPCGExDynMeshInterop)
