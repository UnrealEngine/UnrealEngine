// Copyright Epic Games, Inc. All Rights Reserved.

#include "CADKernelEngine.h"

#ifdef WITH_HOOPS
#include "TechSoftUniqueObjectImpl.h"

namespace UE::CADKernel
{
	namespace TechSoftUtilities
	{
		using namespace UE::CADKernel;

		class FRepresentationToModel
		{
		public:
			FRepresentationToModel(A3DRiRepresentationItem* InRepresentation)
				: Representation(InRepresentation)
			{
			}

			void Execute()
			{
			}

			TSharedPtr<FModel> Model;
			A3DRiRepresentationItem* Representation;
		};
	}

	TSharedPtr<FModel> FTechSoftUtilities::TechSoftToCADKernel(A3DRiRepresentationItem* Representation)
	{
		if (!FTechSoftLibrary::IsInitialized())
		{
			return {};
		}

		TechSoftUtilities::FRepresentationToModel Converter(Representation);

		Converter.Execute();

		return Converter.Model;
	}
}
#else
#endif
