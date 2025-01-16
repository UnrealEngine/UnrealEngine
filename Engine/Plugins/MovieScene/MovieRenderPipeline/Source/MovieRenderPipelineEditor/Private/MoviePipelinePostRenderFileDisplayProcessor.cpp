// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePipelinePostRenderFileDisplayProcessor.h"

#include "MovieGraphImageSequenceOutputNode.h"
#include "MovieRenderPipelineCoreModule.h"

FMoviePipelinePostRenderFileDisplayProcessor::FMoviePipelinePostRenderFileDisplayProcessor(const FMovieGraphPostRenderSettings& InPostRenderSettings)
	: PostRenderSettings(InPostRenderSettings)
{
	
}

void FMoviePipelinePostRenderFileDisplayProcessor::AddFiles(const FMoviePipelineOutputData& InRenderOutputData)
{
	PipelineOutputData.Add(InRenderOutputData);
}

void FMoviePipelinePostRenderFileDisplayProcessor::OpenFiles() const
{
	TArray<FString> FinalListOfFilesToOpen;
	const FMovieGraphPostRenderVideoPlayOptions* FinalPlayOptions = nullptr;
	
	for (FMoviePipelineOutputData& OutputData : PipelineOutputData)
	{
		FFilesToOpen FilesToOpen = FindFilesToOpen(OutputData);

		// FindFilesToOpen() may return files we want to filter out; this is the final list of what should be opened, as well as the settings that
		// contain the application executable to use for opening the files.
		GetFilteredFilesToOpen(FilesToOpen, FinalListOfFilesToOpen, FinalPlayOptions);

		// Settings may dictate that only one job's worth of media should be opened
		if (PostRenderSettings.PostRenderImageSequencePlayOptions.JobPlayback != EMovieGraphJobPlaybackRange::AllJobs)
		{
			break;
		}
	}

	// Open the application with the filtered list of files
	if (!FinalListOfFilesToOpen.IsEmpty() && FinalPlayOptions)
	{
		LaunchFilesWithSettings(FinalListOfFilesToOpen, FinalPlayOptions);
	}
}

FMoviePipelinePostRenderFileDisplayProcessor::FFilesToOpen FMoviePipelinePostRenderFileDisplayProcessor::FindFilesToOpen(FMoviePipelineOutputData& InPipelineOutputData) const
{
	FFilesToOpen FilesToOpen;
	
	if (InPipelineOutputData.GraphData.IsEmpty())
	{
		return FilesToOpen;
	}

	// Each entry in the array is an individual shot's image/video data. The map is keyed by file extension, and the values are the file paths.
	TArray<TMap<FString, TArray<FString>>> ImagesGroupedByShot;
	TArray<TMap<FString, TArray<FString>>> FrameTemplateImagesGroupedByShot;
	TArray<TMap<FString, TArray<FString>>> VideosGroupedByShot;
	
	// Group all rendered images and videos by extension and by frame templated string. If only playing back the first render layer, only capture
	// images generated from the first layer.
	GroupFilesByShot(InPipelineOutputData, ImagesGroupedByShot, FrameTemplateImagesGroupedByShot, VideosGroupedByShot);

	// If getting images by priority order, find the image and video extensions that were used that have the highest priority. Note that the first
	// shot will take precedence over all other shots for this determination.
	FString HighestPriorityImageExtension;
	FString HighestPriorityVideoExtension;
	GetHighestPriorityExtensions(ImagesGroupedByShot, VideosGroupedByShot, HighestPriorityImageExtension, HighestPriorityVideoExtension);

	auto AddImages = [this, &FilesToOpen, &FrameTemplateImagesGroupedByShot](const TArray<FString>& InImagePaths, const uint32 ShotIndex)
	{
		const EMovieGraphPlaybackMethod PlaybackMethod = PostRenderSettings.PostRenderImageSequencePlayOptions.PlaybackMethod;
		const EMovieGraphImageSequencePlaybackRange PlaybackRange = PostRenderSettings.PostRenderImageSequencePlayOptions.PlaybackRange;

		// Only provide the first non-templated frame in some cases
		if ((PlaybackMethod == EMovieGraphPlaybackMethod::OperatingSystem) || (PlaybackRange == EMovieGraphImageSequencePlaybackRange::FirstFrameOnly))
		{
			FilesToOpen.Images.Add(InImagePaths[0]);
			return;
		}
		
		// Otherwise, provide the frame-templated image paths
		const TMap<FString, TArray<FString>>& ImagesByFrameTemplate = FrameTemplateImagesGroupedByShot[ShotIndex];
		for (const TPair<FString, TArray<FString>>& FrameTemplateToFilePaths : ImagesByFrameTemplate)
		{
			for (const FString& ImagePath : InImagePaths)
			{
				if (FrameTemplateToFilePaths.Value.Contains(ImagePath))
				{
					FilesToOpen.Images.Add(FrameTemplateToFilePaths.Key);

					// Found an image that matched this frame templated path; move on to the next frame template and see if a path matches it
					break;
				}
			}
		}
	};

	auto AddVideos = [this, &FilesToOpen](const TArray<FString>& InVideoPaths)
	{
		for (const FString& VideoPath : InVideoPaths)
		{
			const FString& UpperExtension = FPaths::GetExtension(VideoPath).ToUpper();
			
			if (UpperExtension == TEXT("MOV"))
			{
				FilesToOpen.AppleProResMovies.Add(VideoPath);
			}
			else
			{
				FilesToOpen.AvidDNxHRMovies.Add(VideoPath);
			}
		}
	};

	// With all images/videos grouped, and the highest-priority extensions found, find the images or videos that should be returned
	for (int32 ShotIndex = 0; ShotIndex < ImagesGroupedByShot.Num(); ++ShotIndex)
	{
		const TMap<FString, TArray<FString>>& ShotImages = ImagesGroupedByShot[ShotIndex];
		const TMap<FString, TArray<FString>>& ShotVideos = VideosGroupedByShot[ShotIndex];
		
		// Only add the images OR videos with the highest priority if that's what was requested
		if (PostRenderSettings.OutputTypePlayback == EMovieGraphOutputTypePlayback::UsePriorityOrder)
		{
			const int32 ImageExtensionPriorityIndex = GetExtensionPriorityIndex(HighestPriorityImageExtension);
			const int32 VideoExtensionPriorityIndex = GetExtensionPriorityIndex(HighestPriorityVideoExtension);

			// Images have a higher priority
			if (ImageExtensionPriorityIndex < VideoExtensionPriorityIndex)
			{
				if (const TArray<FString>* ImagePaths = ShotImages.Find(HighestPriorityImageExtension))
				{
					AddImages(*ImagePaths, ShotIndex);
				}
			}
			// Videos have a higher priority
			else
			{
				if (const TArray<FString>* VideoPaths = ShotVideos.Find(HighestPriorityVideoExtension))
				{
					AddVideos(*VideoPaths);
				}
			}
		}
		else
		{
			// If not adding just the images/videos with the highest priority extension, add all images/videos that were found
			for (const TPair<FString, TArray<FString>>& ImagesByExtension : ShotImages)
			{
				AddImages(ImagesByExtension.Value, ShotIndex);
			}

			for (const TPair<FString, TArray<FString>>& VideosByExtension : ShotVideos)
			{
				AddVideos(VideosByExtension.Value);
			}
		}
	}

	FilesToOpen.HighestPriorityImageExtension = HighestPriorityImageExtension;
	FilesToOpen.HighestPriorityVideoExtension = HighestPriorityVideoExtension;

	return FilesToOpen;
}

void FMoviePipelinePostRenderFileDisplayProcessor::GetFilteredFilesToOpen(const FFilesToOpen& InFilesToOpen, TArray<FString>& OutFilteredFilesToOpen, const FMovieGraphPostRenderVideoPlayOptions*& OutFilteredPlayOptions) const
{
	// Only update the play options if no filtered files have been provided yet. If there ARE filtered files already, that means that we're processing
	// files that are not part of the first job. The first job's files should dictate what the play options are.
	auto MaybeAssignPlayOptions = [&OutFilteredPlayOptions, &OutFilteredFilesToOpen](const FMovieGraphPostRenderVideoPlayOptions* InNewPlayOptions)
	{
		if (OutFilteredFilesToOpen.IsEmpty())
		{
			OutFilteredPlayOptions = InNewPlayOptions;
		}
	};
	
	// If there are both images and videos returned, and Play All Output Types is specified on the images, find the media type with the highest
	// priority and use the player for that.
	const bool bPlayAllOutputTypes = (PostRenderSettings.OutputTypePlayback == EMovieGraphOutputTypePlayback::PlayAllOutputTypes);
	const bool bHasImagesAndVideos = !InFilesToOpen.Images.IsEmpty() && (!InFilesToOpen.AppleProResMovies.IsEmpty() || !InFilesToOpen.AvidDNxHRMovies.IsEmpty());
	if (bPlayAllOutputTypes && bHasImagesAndVideos)
	{
		const int32 ImagePriority = GetExtensionPriorityIndex(InFilesToOpen.HighestPriorityImageExtension);
		const int32 ProResPriority = GetExtensionPriorityIndex(TEXT("MOV"));
		const int32 AvidPriority = GetExtensionPriorityIndex(TEXT("MXF"));

		FString PlayerWithPriority;

		// Find the player that should be used, based on the media type with the highest priority
		if ((ImagePriority < ProResPriority) && (ImagePriority < AvidPriority))
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderImageSequencePlayOptions);
			PlayerWithPriority = PostRenderSettings.PostRenderImageSequencePlayOptions.PlayerExecutable.FilePath;
		}
		else if ((ProResPriority < ImagePriority) && (ProResPriority < AvidPriority))
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderAppleProResPlayOptions);
			PlayerWithPriority = PostRenderSettings.PostRenderAppleProResPlayOptions.PlayerExecutable.FilePath;
		}
		else
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderAvidDNxHRPlayOptions);
			PlayerWithPriority = PostRenderSettings.PostRenderAvidDNxHRPlayOptions.PlayerExecutable.FilePath;
		}

		// Only return the media that opens with the player associated with the highest-priority media
		if (PostRenderSettings.PostRenderImageSequencePlayOptions.PlayerExecutable.FilePath == PlayerWithPriority)
		{
			OutFilteredFilesToOpen.Append(InFilesToOpen.Images);
		}
		if (PostRenderSettings.PostRenderAppleProResPlayOptions.PlayerExecutable.FilePath == PlayerWithPriority)
		{
			OutFilteredFilesToOpen.Append(InFilesToOpen.AppleProResMovies);
		}
		if (PostRenderSettings.PostRenderAvidDNxHRPlayOptions.PlayerExecutable.FilePath == PlayerWithPriority)
		{
			OutFilteredFilesToOpen.Append(InFilesToOpen.AvidDNxHRMovies);
		}
	}
	else
	{
		// If the Playback Type isn't PlayAllOutputTypes, only images or movies will be specified in FilesToOpen; just provide whatever files were
		// given by FilesToOpen in this case.
		if (!InFilesToOpen.Images.IsEmpty())
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderImageSequencePlayOptions);
			OutFilteredFilesToOpen.Append(InFilesToOpen.Images);
		}
		else if (!InFilesToOpen.AppleProResMovies.IsEmpty())
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderAppleProResPlayOptions);
			OutFilteredFilesToOpen.Append(InFilesToOpen.AppleProResMovies);
		}
		else
		{
			MaybeAssignPlayOptions(&PostRenderSettings.PostRenderAvidDNxHRPlayOptions);
			OutFilteredFilesToOpen.Append(InFilesToOpen.AvidDNxHRMovies);
		}
	}
}

void FMoviePipelinePostRenderFileDisplayProcessor::GroupFilesByShot(
	FMoviePipelineOutputData& InPipelineOutputData,
	TArray<TMap<FString, TArray<FString>>>& InImagesGroupedByShot,
	TArray<TMap<FString, TArray<FString>>>& InFrameTemplateImagesGroupedByShot,
	TArray<TMap<FString, TArray<FString>>>& InVideosGroupedByShot) const
{
	// OutputData is an individual shot's collection of rendered output (images + movies)
	for (FMovieGraphRenderOutputData& OutputData : InPipelineOutputData.GraphData)
	{
		TMap<FString, TArray<FString>>& ImagesByExtension = InImagesGroupedByShot.AddDefaulted_GetRef();
		TMap<FString, TArray<FString>>& ImagesByFrameTemplate = InFrameTemplateImagesGroupedByShot.AddDefaulted_GetRef();
		TMap<FString, TArray<FString>>& VideosByExtension = InVideosGroupedByShot.AddDefaulted_GetRef();

		const bool bFirstRenderLayerOnly_Images = (PostRenderSettings.PostRenderImageSequencePlayOptions.RenderLayerPlayback == EMovieGraphRenderLayerPlaybackRange::FirstRenderLayerOnly);
		const bool bFirstRenderLayerOnly_ProRes = (PostRenderSettings.PostRenderAppleProResPlayOptions.RenderLayerPlayback == EMovieGraphRenderLayerPlaybackRange::FirstRenderLayerOnly);
		const bool bFirstRenderLayerOnly_Avid = (PostRenderSettings.PostRenderAvidDNxHRPlayOptions.RenderLayerPlayback == EMovieGraphRenderLayerPlaybackRange::FirstRenderLayerOnly);
		
		// Sort the render layers by index. This will allow us to only get files from the first render layer rendered if the "First Render Layer Only"
		// setting is turned on.
		OutputData.RenderLayerData.ValueSort([](const FMovieGraphRenderLayerOutputData& A, const FMovieGraphRenderLayerOutputData& B)
		{
			return A.RenderLayerIndex < B.RenderLayerIndex;
		});

		// Keep track of the render layer that media types were first found in
		FString ImagesFirstFoundOnLayer;
		FString ProResFirstFoundOnLayer;
		FString AvidFirstFoundOnLayer;

		// Add the images/videos for each render layer within the shot (only the first render layer may be considered depending on settings)
		for (const TPair<FMovieGraphRenderDataIdentifier, FMovieGraphRenderLayerOutputData>& PassData : OutputData.RenderLayerData)
		{
			// For each node type that generated files within the render layer, add its files
			for (const TPair<FSoftClassPath, FMovieGraphStringArray>& NodeToFiles : PassData.Value.NodeTypeToFilePaths)
			{
				const UClass* NodeClass = NodeToFiles.Key.ResolveClass();
				if (!NodeClass)
				{
					UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Found an invalid node type while determining the media to display post-render. This node's media will be skipped."));
					continue;
				}

				// It's unfortunate that we have to identify nodes by name here in some cases, but we cannot compare directly against the static class
				// due to some nodes being in plugins.
				const bool bIsImageNode = NodeClass->IsChildOf(UMovieGraphImageSequenceOutputNode::StaticClass());
				const bool bIsProResNode = NodeClass->GetName().Contains(TEXT("ProRes"), ESearchCase::CaseSensitive);
				const bool bIsAvidNode = NodeClass->GetName().Contains(TEXT("Avid"), ESearchCase::CaseSensitive);
				
				// Don't continue processing this node if the node's media type has already been found for this render layer. Note that the render
				// layer name check is to allow media of the same category (eg, several image types like PNG and EXR) to be processed for a single
				// render layer. This loop should process all nodes within the render layer.
				if (bIsImageNode && bFirstRenderLayerOnly_Images && (!ImagesFirstFoundOnLayer.IsEmpty() && ImagesFirstFoundOnLayer != PassData.Key.LayerName))
				{
					continue;
				}
				if (bIsProResNode && bFirstRenderLayerOnly_ProRes && (!ProResFirstFoundOnLayer.IsEmpty() && ProResFirstFoundOnLayer != PassData.Key.LayerName))
				{
					continue;
				}
				if (bIsAvidNode && bFirstRenderLayerOnly_Avid && (!AvidFirstFoundOnLayer.IsEmpty() && AvidFirstFoundOnLayer != PassData.Key.LayerName))
				{
					continue;
				}

				// For all files generated by the node, categorize it either by extension and/or frame template (for images)
				for (const FString& NodeFile : NodeToFiles.Value.Array)
				{
					const FString Extension = FPaths::GetExtension(NodeFile).ToUpper();
					if (Extension.IsEmpty())
					{
						continue;
					}
					
					if (bIsImageNode)
					{
						ImagesFirstFoundOnLayer = PassData.Key.LayerName;
						ImagesByExtension.FindOrAdd(Extension).Add(NodeFile);

						// The render layer will contain a set of frame templated file paths, in addition to normal file paths. Determine if this
						// file should be associated with any of these frame templated paths (matched by extension).
						for (const FString& FrameTemplatedFilePath : PassData.Value.FrameTemplatedFilePaths)
						{
							if (FPaths::GetExtension(FrameTemplatedFilePath).ToUpper() == Extension)
							{
								ImagesByFrameTemplate.FindOrAdd(FrameTemplatedFilePath).Add(NodeFile);
								break;
							}
						}
					}
					else
					{
						if (bIsProResNode)
						{
							ProResFirstFoundOnLayer = PassData.Key.LayerName;
						}
						else if (bIsAvidNode)
						{
							AvidFirstFoundOnLayer = PassData.Key.LayerName;
						}
						
						VideosByExtension.FindOrAdd(Extension).Add(NodeFile);
					}
				}
			}
		}
	}
}

void FMoviePipelinePostRenderFileDisplayProcessor::GetHighestPriorityExtensions(
	const TArray<TMap<FString, TArray<FString>>>& InImagesGroupedByShot,
	const TArray<TMap<FString, TArray<FString>>>& InVideosGroupedByShot,
	FString& OutHighestPriorityImageExtension,
	FString& OutHighestPriorityVideoExtension) const
{
	// Assign the given extension (InExtensionToTest_Uppercase) as the highest-priority extension (OutHighestPriorityExtension) if any media contained in
	// InMediaGroupedByShot matches the extension.
	auto MaybeAssignExtensionAsHighestPriority = [](const TArray<TMap<FString, TArray<FString>>>& InMediaGroupedByShot, const FString& InExtensionToTest_Uppercase, FString& OutHighestPriorityExtension)
	{
		// The first shot always takes precedence over all other shots as far as which extensions are considered highest priority
		const TMap<FString, TArray<FString>>& FirstShotMedia = InMediaGroupedByShot[0];

		// Media within the shot is grouped by extension (hence why the keys are used)
		TArray<FString> ExtensionsUsedWithinShot;
		TArray<FString> ExtensionsUsedWithinShot_Uppercase;
		FirstShotMedia.GetKeys(ExtensionsUsedWithinShot);
		Algo::Transform(ExtensionsUsedWithinShot, ExtensionsUsedWithinShot_Uppercase, [](const FString& InExtension) { return InExtension.ToUpper(); });

		if (ExtensionsUsedWithinShot_Uppercase.Contains(InExtensionToTest_Uppercase))
		{
			OutHighestPriorityExtension = InExtensionToTest_Uppercase;
		}
	};
	
	// Iterate the priority list in order of highest priority to lowest priority. The first extensions in this list that actually had media generated
	// for them will be deemed the highest priority extensions (eg, if EXR is first in the priority list, and EXR files were actually generated, EXR
	// would be the highest priority image extension).
	for (const FString& Extension : PostRenderSettings.OutputTypePriorityOrder)
	{
		// Do all extension comparisons in uppercase for consistency
		const FString Extension_Uppercase = Extension.ToUpper();

		// Find the highest priority image extension
		if (!InImagesGroupedByShot.IsEmpty() && OutHighestPriorityImageExtension.IsEmpty())
		{
			MaybeAssignExtensionAsHighestPriority(InImagesGroupedByShot, Extension_Uppercase, OutHighestPriorityImageExtension);
		}

		// Find the highest priority video extension
		if (!InVideosGroupedByShot.IsEmpty() && OutHighestPriorityVideoExtension.IsEmpty())
		{
			MaybeAssignExtensionAsHighestPriority(InVideosGroupedByShot, Extension_Uppercase, OutHighestPriorityVideoExtension);
		}
	}
}

void FMoviePipelinePostRenderFileDisplayProcessor::LaunchFilesWithSettings(const TArray<FString>& InFilesToOpen, const FMovieGraphPostRenderVideoPlayOptions* InPlayOptions) const
{
	if (InPlayOptions->PlaybackMethod == EMovieGraphPlaybackMethod::OperatingSystem)
	{
		// Only one frame will be displayed if the OS is being used to open images
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*InFilesToOpen[0]);
	}
	else
	{
		// No quotes around the executable path
		const FString ExecutablePath = InPlayOptions->PlayerExecutable.FilePath;
		FString ExecutablePathNoQuotes = ExecutablePath.Replace(TEXT("\""), TEXT(""));
		FPaths::NormalizeFilename(ExecutablePathNoQuotes);
		
		// Make sure the paths are in the right format for the platform
		TArray<FString> TransformedFilePaths = InFilesToOpen;
		for (FString& FileToOpen : TransformedFilePaths)
		{
			FPaths::MakePlatformFilename(FileToOpen);
		}
		
		const FString CommandLineArguments = FString::Format(TEXT("{0} {1}"), {
			InPlayOptions->AdditionalCommandLineArguments,
			FString::Join(TransformedFilePaths, TEXT(" "))
		});
		
		// Open the images in the selected application
		constexpr bool bLaunchDetached = true;
		constexpr bool bLaunchHidden = false;
		constexpr bool bLaunchReallyHidden = false;
		const FProcHandle ProcHandle = FPlatformProcess::CreateProc(*ExecutablePathNoQuotes, *CommandLineArguments, bLaunchDetached, bLaunchHidden, bLaunchReallyHidden, nullptr, 0, nullptr, nullptr, nullptr);
		if (!ProcHandle.IsValid())
		{
			const FString FinalCommandString = FString::Format(TEXT("{0} {1}"), {ExecutablePathNoQuotes, CommandLineArguments});
			UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Unable to open the post-render media viewer. Ensure the executable and its command line arguments have been specified correctly in Editor Preferences. The command that was run: [%s]"), *FinalCommandString);
		}
	}
}

int32 FMoviePipelinePostRenderFileDisplayProcessor::GetExtensionPriorityIndex(const FString& InExtension) const
{
	const int32 ExtensionPriority = PostRenderSettings.OutputTypePriorityOrder.Find(InExtension);

	// Extensions that have a lower index in the array have the highest priority, thus if the extension was not found (-1), it should be
	// assigned a very high priority number so it is not considered a high priority (10000 is arbitrary).
	return (ExtensionPriority == INDEX_NONE) ? 10000 : ExtensionPriority;
}