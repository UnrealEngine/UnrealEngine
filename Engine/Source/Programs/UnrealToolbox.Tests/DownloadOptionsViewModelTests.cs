// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using EpicGames.Horde;
using EpicGames.Horde.Storage;
using UnrealToolbox.Plugins.Artifacts;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class DownloadOptionsViewModelTests
	{
		static readonly Uri s_server = new Uri("https://horde.example.com/");

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedRefreshClearsThePreviousArtifact(bool descriptorExists)
		{
			string directory = CreateDirectory();
			try
			{
				string descriptorFile = Path.Combine(directory, "Rejected.uartifact");
				if (descriptorExists)
				{
					await File.WriteAllTextAsync(descriptorFile, "not a descriptor");
				}

				DownloadOptionsViewModel viewModel = new DownloadOptionsViewModel(new Window(), new DownloadSettings { OutputDir = directory }, null);
				viewModel.Artifact = new ArtifactInfo(null, "Previous", null, null, null, null, null, null, null, s_server, new RefName("default"));
				viewModel.ArtifactUrl = new Uri(descriptorFile);

				Assert.False(await viewModel.RefreshArtifactAsync());
				Assert.Null(viewModel.Artifact);
				Assert.Null(viewModel.GetDownloadOptions());
				Assert.NotEmpty(viewModel.ErrorMessage);
			}
			finally
			{
				Directory.Delete(directory, true);
			}
		}

		[AvaloniaFact]
		public async Task OlderRefreshDoesNotReplaceTheResultOfANewerOne()
		{
			using GatedHandler handler = new GatedHandler();
			HordeToolMarketplaceTests.FakeHordeClient client = new HordeToolMarketplaceTests.FakeHordeClient(true)
			{
				ServerUrl = s_server,
				HttpClientFactory = () => new HordeHttpClient(new HttpClient(handler, disposeHandler: false) { BaseAddress = s_server })
			};

			string directory = CreateDirectory();
			try
			{
				DownloadOptionsViewModel viewModel = new DownloadOptionsViewModel(new Window(), new DownloadSettings { OutputDir = directory }, new HordeToolMarketplaceTests.FakeHordeClientProvider(client));

				// The older refresh waits on the server while the user picks a descriptor file
				viewModel.ArtifactUrl = new Uri(s_server, "api/v2/artifacts/0123456789abcdef01234567");
				Task<bool> olderRefresh = viewModel.RefreshArtifactAsync();
				await handler.RequestReceived.WaitAsync(TimeSpan.FromSeconds(10));

				viewModel.ArtifactUrl = new Uri(Path.Combine(directory, "Missing.uartifact"));
				Assert.False(await viewModel.RefreshArtifactAsync());
				Assert.Equal("Artifact descriptor not found.", viewModel.ErrorMessage);

				handler.Respond(HttpStatusCode.InternalServerError);
				Assert.False(await olderRefresh.WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.Equal("Artifact descriptor not found.", viewModel.ErrorMessage);
				Assert.Null(viewModel.Artifact);
				Assert.False(viewModel.ShowUrlSpinner);
			}
			finally
			{
				Directory.Delete(directory, true);
			}
		}

		static string CreateDirectory()
		{
			string directory = Path.Combine(TestDirectories.GetTempPath(), nameof(DownloadOptionsViewModelTests), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(directory);
			return directory;
		}

		// Holds the artifact request until the test responds
		sealed class GatedHandler : HttpMessageHandler
		{
			readonly TaskCompletionSource _requestReceived = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<HttpResponseMessage> _response = new TaskCompletionSource<HttpResponseMessage>(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task RequestReceived => _requestReceived.Task;

			public void Respond(HttpStatusCode statusCode)
				=> _response.SetResult(new HttpResponseMessage(statusCode));

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				_requestReceived.TrySetResult();
				return _response.Task.WaitAsync(cancellationToken);
			}
		}
	}
}
