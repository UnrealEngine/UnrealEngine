// Copyright Epic Games, Inc. All Rights Reserved.

#include "IREECompilerRDG.h"

#ifdef WITH_IREE_DRIVER_RDG
#if WITH_EDITOR

// SPIR-V to HLSL
#include "CrossCompiler.h"
#include "CrossCompilerCommon.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerDefinitions.h"

// UE shader compilation
#include "NNERuntimeIREEShaderShared.h"
#include "ShaderParameterMetadataBuilder.h"

#include "GenericPlatform/GenericPlatformFile.h"
#include "GenericPlatform/GenericPlatformMisc.h"
#include "GenericPlatform/GenericPlatformProcess.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "IREEDriverRDGLog.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Misc/MonitoredProcess.h"
#include "Misc/Paths.h"
#include "NNE.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Templates/SharedPointer.h"

namespace UE::IREE::Compiler
{
	namespace RDG
	{
		namespace Private
		{
			bool ResolveEnvironmentVariables(FString& String)
			{
				const FString StartString = "$ENV{";
				const FString EndString = "}";
				FString ResultString = String;
				int32 StartIndex = ResultString.Find(StartString, ESearchCase::CaseSensitive);
				while (StartIndex != INDEX_NONE)
				{
					StartIndex += StartString.Len();
					int32 EndIndex = ResultString.Find(EndString, ESearchCase::CaseSensitive, ESearchDir::FromStart, StartIndex);
					if (EndIndex > StartIndex)
					{
						FString EnvironmentVariableName = ResultString.Mid(StartIndex, EndIndex - StartIndex);
						FString EnvironmentVariableValue = FPlatformMisc::GetEnvironmentVariable(*EnvironmentVariableName);
						if (EnvironmentVariableValue.IsEmpty())
						{
							return false;
						}
						else
						{
							ResultString.ReplaceInline(*(StartString + EnvironmentVariableName + EndString), *EnvironmentVariableValue, ESearchCase::CaseSensitive);
						}
					}
					else
					{
						return false;
					}
					StartIndex = ResultString.Find(StartString, ESearchCase::CaseSensitive);
				}
				String = ResultString;
				return true;
			}

			FString GetSharedLibraryEntryPointName(const FString& HeaderString)
			{
				FString SearchString = "iree_hal_executable_library_header_t**";
				int32 Start = HeaderString.Find(SearchString);
				if (Start == INDEX_NONE)
				{
					return "";
				}
				Start += SearchString.Len();
				int32 End = HeaderString.Find("(", ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
				if (End <= Start)
				{
					return "";
				}
				return HeaderString.Mid(Start, End - Start).TrimStartAndEnd();
			}

			void RunCommand(const FString& Command, const FString& Arguments, const FString& LogFilePath = FString())
			{
				int32 ReturnCode = 0;
				bool IsCanceled = false;

				FMonitoredProcess Process(Command, Arguments, true);
				Process.OnCompleted().BindLambda([&ReturnCode] (int32 _ReturnCode) { ReturnCode = _ReturnCode; });
				Process.OnCanceled().BindLambda([&IsCanceled] (){ IsCanceled = true; });

				if (!Process.Launch())
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("Failed to launch subprocess!"));
					return;
				}

				while (Process.Update())
				{
					// Poll until process has finished
				}

				if (IsCanceled)
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("Execution of subprocess was canceled!"));
				}
				else if (ReturnCode)
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("Subprocess exited with non-zero code %d"), ReturnCode);
				}

				if (!LogFilePath.IsEmpty())
				{
					FFileHelper::SaveStringToFile(Process.GetFullOutputWithoutDelegate(), *LogFilePath);

					UE_LOG(LogIREEDriverRDG, Log, TEXT("Saved subprocess output to: %s"), *LogFilePath);
				}
			}

			bool ConvertSpirvToHLSL(const FString& Filepath, const FString& EntryPointName)
			{
				FString OutputFilepath = FPaths::GetBaseFilename(Filepath, false) + ".hlsl";

				TArray<uint8> SpirvCode;
				if (!FFileHelper::LoadFileToArray(SpirvCode, *Filepath))
				{
					UE_LOG(LogIREEDriverRDG, Log, TEXT("Could not load file to array: %s"), *Filepath);
					return false;
				}

				CrossCompiler::FShaderConductorContext CompilerContext;

				FString ShaderSource;
				FString VirtualSourceFilePath;
				FShaderCompilerDefinitions AdditionalDefines;

				if (!CompilerContext.LoadSource(ShaderSource, VirtualSourceFilePath, EntryPointName, EShaderFrequency::SF_Compute, &AdditionalDefines))
				{
					UE_LOG(LogIREEDriverRDG, Log, TEXT("Shader condutor could not load source"));
					return false;
				}

				CrossCompiler::FShaderConductorOptions Options;
				CrossCompiler::FShaderConductorTarget Target;
				Target.Language = CrossCompiler::EShaderConductorLanguage::Hlsl;
				Target.Version = 62;

				FString HlslSource;
				bool Result = false;
				try
				{
					Result = CompilerContext.CompileSpirvToSource(Options, Target, SpirvCode.GetData(), SpirvCode.Num(), HlslSource);
				}
				catch(const std::exception& Exception)
				{
					UE_LOG(LogIREEDriverRDG, Log, TEXT("Error when compiling Spirv to source %hs"), Exception.what());
					return false;
				}
				
				
				if (Result)
				{
					if (!FFileHelper::SaveStringToFile(HlslSource, *OutputFilepath))
					{
						UE_LOG(LogIREEDriverRDG, Log, TEXT("Could not save HLSL source string to file %s"), *OutputFilepath);
						return false;
					}
				}

				return Result;
			}

			bool CompileShader(const FString& Filepath, const FString& EntryPointName, const ITargetPlatform* TargetPlatform)
			{
				FString OutputFilepath = FPaths::GetBaseFilename(Filepath, false) + ".ireeshadermap";

				FString HlslSource;
				if (!FFileHelper::LoadFileToString(HlslSource, *Filepath))
				{
					UE_LOG(LogIREEDriverRDG, Log, TEXT("Could not load file to HLSL source string: %s"), *Filepath);
					return false;
				}

				const ERHIFeatureLevel::Type CacheFeatureLevel = GMaxRHIFeatureLevel;
				const EShaderPlatform ShaderPlatform = GShaderPlatformForFeatureLevel[CacheFeatureLevel];
				FShaderParametersMetadata* ShaderParameterMetadata = nullptr;
				{
					FShaderParametersMetadataBuilder Builder;
					Builder.AddRDGBufferUAV(TEXT("_resource_var_0_0_"), TEXT("RWByteAddressBuffer"));
					Builder.AddRDGBufferUAV(TEXT("_resource_var_0_1_"), TEXT("RWByteAddressBuffer"));
					Builder.AddRDGBufferUAV(TEXT("_resource_var_0_2_"), TEXT("RWByteAddressBuffer"));

					ShaderParameterMetadata = Builder.Build(FShaderParametersMetadata::EUseCase::ShaderParameterStruct, TEXT("iree_add_parameters"));
				}

				TUniquePtr<FNNERuntimeIREEResource> KernelResource = MakeUnique<FNNERuntimeIREEResource>();
				KernelResource->SetupResource(
					CacheFeatureLevel,
					EntryPointName, // TODO include module name,
					EntryPointName,
					FString(),
					HlslSource,
					ShaderParameterMetadata,
					FName()
				);

				if (!KernelResource->CacheShaders(ShaderPlatform, TargetPlatform, true, true))
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("Failed to compile FNNERuntimeIREEResource [%s] for platform [%s]."), *KernelResource->GetFriendlyName(), *LegacyShaderPlatformToShaderFormat(ShaderPlatform).ToString());
				}

				TArray/*64*/<uint8> ResultData;
				FMemoryWriter/*64*/ Writer(ResultData, /*bIsPersitent =*/ true);

				KernelResource->SerializeShaderMap(Writer);

				FFileHelper::SaveArrayToFile(ResultData, *OutputFilepath);

				return true;
			}
		} // Private

		FCompiler::FCompiler(const ITargetPlatform* InTargetPlatform, const FString& InCompilerCommand, const FString& InLinkerCommand, const FString& InSharedLibExt, TConstArrayView<FBuildTarget> InBuildTargets) : TargetPlatform(InTargetPlatform), CompilerCommand(InCompilerCommand), LinkerCommand(InLinkerCommand), SharedLibExt(InSharedLibExt), BuildTargets(InBuildTargets)
		{
			
		}

		TUniquePtr<FCompiler> FCompiler::Make(const ITargetPlatform* TargetPlatform)
		{
			using namespace Private;

			const FString TargetPlatformName = TargetPlatform ? TargetPlatform->IniPlatformName() : UGameplayStatics::GetPlatformName();

			FString PluginDir = FPaths::ConvertRelativePathToFull(*IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME)->GetBaseDir());
			FString BuildConfigFileName = FString("IREE_") + UGameplayStatics::GetPlatformName() + "_To_" + TargetPlatformName + ".json";
			TArray<FString> BuildConfigFilePaths =
			{
				FPaths::Combine(FPaths::ConvertRelativePathToFull(*FPaths::ProjectConfigDir()), BuildConfigFileName),
				FPaths::Combine(PluginDir, "Config", BuildConfigFileName),
				FPaths::Combine(FPaths::ConvertRelativePathToFull(*FPaths::EngineDir()), "Platforms", TargetPlatformName, "Plugins", UE_PLUGIN_NAME, "Config", BuildConfigFileName),
				FPaths::Combine(FPaths::ConvertRelativePathToFull(*FPaths::EngineDir()), "Platforms", TargetPlatformName, "Plugins", "Experimental", UE_PLUGIN_NAME, "Config", BuildConfigFileName)
			};

			FString CompilerCommand;
			FString LinkerCommand;
			FString SharedLibExt;
			TArray<FBuildTarget> BuildTargets;
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
			for (FString BuildConfigFilePath : BuildConfigFilePaths)
			{
				if (PlatformFile.FileExists(*BuildConfigFilePath))
				{
					FString BuildConfigFileString;
					if (FFileHelper::LoadFileToString(BuildConfigFileString, *BuildConfigFilePath))
					{
						TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(BuildConfigFileString);
						TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);
						FBuildConfig BuildConfig;
						if (FJsonSerializer::Deserialize(JsonReader, JsonObject) && JsonObject.IsValid() && BuildConfig.FromJson(JsonObject))
						{
							if (BuildConfig.BuildTargets.IsEmpty())
							{
								UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not find targets in %s"), *BuildConfigFilePath);
								continue;
							}

							FString TmpCompilerCommand;
							for (int32 i = 0; i < BuildConfig.CompilerCommand.Num(); i++)
							{
								if (ResolveEnvironmentVariables(BuildConfig.CompilerCommand[i]))
								{
									BuildConfig.CompilerCommand[i].ReplaceInline(*FString("${PLUGIN_DIR}"), *PluginDir);
									BuildConfig.CompilerCommand[i].ReplaceInline(*FString("${PROJECT_DIR}"), *FPaths::ProjectDir());
									if (PlatformFile.FileExists(*BuildConfig.CompilerCommand[i]))
									{
										TmpCompilerCommand = BuildConfig.CompilerCommand[i];
										break;
									}
								}
								else
								{
									UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not replace environment variables in %s"), *BuildConfig.CompilerCommand[i]);
								}
							}
							if (TmpCompilerCommand.IsEmpty())
							{
								UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not find the compiler executable in %s"), *BuildConfigFilePath);
								continue;
							}

							FString TmpLinkerCommand;
							for (int32 i = 0; i < BuildConfig.LinkerCommand.Num(); i++)
							{
								if (ResolveEnvironmentVariables(BuildConfig.LinkerCommand[i]))
								{
									BuildConfig.LinkerCommand[i].ReplaceInline(*FString("${PLUGIN_DIR}"), *PluginDir);
									BuildConfig.LinkerCommand[i].ReplaceInline(*FString("${PROJECT_DIR}"), *FPaths::ProjectDir());
									if (PlatformFile.FileExists(*BuildConfig.LinkerCommand[i]))
									{
										TmpLinkerCommand = BuildConfig.LinkerCommand[i];
										break;
									}
								}
								else
								{
									UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not replace environment variables in %s"), *BuildConfig.LinkerCommand[i]);
								}
							}
							if (TmpLinkerCommand.IsEmpty())
							{
								UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not find the linker executable in %s"), *BuildConfigFilePath);
								continue;
							}

							CompilerCommand = TmpCompilerCommand;
							LinkerCommand = TmpLinkerCommand;
							SharedLibExt = BuildConfig.SharedLibExt;
							BuildTargets = BuildConfig.BuildTargets;
							break;
						}
						else
						{
							UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not parse build config file %s"), *BuildConfigFilePath);
						}
					}
					else
					{
						UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG could not read build config file %s"), *BuildConfigFilePath);
					}
				}
			}
			if (CompilerCommand.IsEmpty() || LinkerCommand.IsEmpty() || BuildTargets.IsEmpty())
			{
				return TUniquePtr<FCompiler>();
			}
			return TUniquePtr<FCompiler>(new FCompiler(TargetPlatform, CompilerCommand, LinkerCommand, SharedLibExt, BuildTargets));
		}

		bool FCompiler::CompileMlir(TConstArrayView<uint8> InFileData, const FString& InModelName, const FString& InOutputDir, FIREECompileRDGCompilerResultCPU& OutCompilerResult)
		{
			using namespace Private;

			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

			FString InputFilePath = FPaths::Combine(InOutputDir, InModelName) + ".mlir";
			if (!PlatformFile.FileExists(*InputFilePath))
			{
				SCOPED_NAMED_EVENT_TEXT("InputFile", FColor::Magenta);

				FFileHelper::SaveArrayToFile(InFileData, *InputFilePath);
			}

			bool bResult = true;
			for (int32 i = 0; i < BuildTargets.Num(); i++)
			{
				FString IntermediateDirPath = FPaths::Combine(InOutputDir, BuildTargets[i].Architecture);
				PlatformFile.CreateDirectoryTree(*IntermediateDirPath);
				FString IntermediateFilePathNoExt = FPaths::Combine(IntermediateDirPath, InModelName);
				FString VmfbFilePath = IntermediateFilePathNoExt + ".vmfb";

				FString CompilerArguments = TEXT("--iree-hal-target-backends=vulkan-spirv --iree-hal-dump-executable-binaries-to=${BINARIES_PATH} -o ${VMFB_PATH} ${INPUT_PATH}");
				CompilerArguments.ReplaceInline(*FString("${BINARIES_PATH}"), *(FString("\"") + IntermediateDirPath + "\""));
				CompilerArguments.ReplaceInline(*FString("${VMFB_PATH}"), *(FString("\"") + VmfbFilePath + "\""));
				CompilerArguments.ReplaceInline(*FString("${INPUT_PATH}"), *(FString("\"") + InputFilePath + "\""));

				RunCommand(CompilerCommand, CompilerArguments, IntermediateFilePathNoExt + "_compile-log.txt");

				if (!PlatformFile.FileExists(*VmfbFilePath))
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("IREECompilerRDG failed to compile the model \"%s\" using the command:"), *InputFilePath);
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("\"%s\" %s"), *CompilerCommand, *CompilerArguments);
					bResult = false;
					continue;
				}

				// TODO get entry point name from IREE compiler
				const FString SpirvEntryPointName = TEXT("add_dispatch_0_generic_4_f32");

				TArray<FString> SpirvFilenames;
				PlatformFile.FindFiles(SpirvFilenames, *IntermediateDirPath, TEXT(".spv"));
				if (SpirvFilenames.IsEmpty())
				{
					UE_LOG(LogIREEDriverRDG, Warning, TEXT("No SPIR-V files generated."));
				}
				for (const FString& Filename : SpirvFilenames)
				{
					UE_LOG(LogIREEDriverRDG, Log, TEXT("Spirv %s"), *Filename);

					ConvertSpirvToHLSL(Filename, SpirvEntryPointName);
				}

				const FString HlslEntryPointName = TEXT("main");

				TArray<FString> HlslFilenames;
				PlatformFile.FindFiles(HlslFilenames, *IntermediateDirPath, TEXT(".hlsl"));
				check(HlslFilenames.Num() == SpirvFilenames.Num());

				for (const FString& Filename : HlslFilenames)
				{

					CompileShader(Filename, HlslEntryPointName, TargetPlatform);
				}

				TArray<FString> ShaderMapFilenames;
				PlatformFile.FindFiles(ShaderMapFilenames, *IntermediateDirPath, TEXT(".ireeshadermap"));
				check(ShaderMapFilenames.Num() == SpirvFilenames.Num());

				check(ShaderMapFilenames.Num() == 1); // TODO

				FIREECompileRDGArchitectureInfoCPU ArchitectureInfo;
				ArchitectureInfo.Architecture = BuildTargets[i].Architecture;
				ArchitectureInfo.RelativeDirPath = BuildTargets[i].Architecture;
				ArchitectureInfo.VmfbFileName = InModelName + ".vmfb";
				ArchitectureInfo.SharedLibraryFileName = FPaths::GetCleanFilename(ShaderMapFilenames[0]);
				OutCompilerResult.ArchitectureInfos.Add(MoveTemp(ArchitectureInfo));
			}

			bResult &= !OutCompilerResult.ArchitectureInfos.IsEmpty();
			
			if (!bResult)
			{
				OutCompilerResult.ArchitectureInfos.Empty();
			}
			
			return bResult;
		}
	} // namespace RDG
} // namespace UE::IREE::Compiler

#endif // WITH_EDITOR
#endif // WITH_IREE_DRIVER_RDG