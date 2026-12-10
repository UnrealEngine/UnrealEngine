// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.BuildHealth;
using EpicGames.Horde.Projects;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Users;
using HordeServer.Projects;
using HordeServer.Streams;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Mvc;

namespace HordeServer.Tests.BuildHealth
{
	[TestClass]
	public class BuildHealthFilterCollectionTests : BuildTestSetup
	{
		private readonly StreamId _streamId = new("ue5-main");

		[TestInitialize]
		public async Task UpdateConfigAsync()
		{
			await UpdateConfigAsync(globalConfig =>
			{
				ProjectConfig projectConfig = new() { Id = new ProjectId("ue5") };
				projectConfig.Streams.Add(new StreamConfig { Id = _streamId });
				globalConfig.Plugins.GetBuildConfig().Projects.Add(projectConfig);
			});
		}

		[TestMethod]
		public async Task TestAddBuildHealthFilterAsync()
		{
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			ProjectId expectedProject = new ProjectId("ue5");
			string expectedFilterQuery = "SomeCompletePath?isDebug=true";
			string expectedFilterName = "NewFilter";

			request.FilterProject = expectedProject;
			request.FilterQuery = expectedFilterQuery;
			request.FilterName = expectedFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);

			Assert.IsNotNull(response);
			Assert.IsNotNull(response.Value);
			Assert.AreEqual(expectedProject, response.Value.FilterProject);
			Assert.AreEqual(expectedFilterQuery, response.Value.FilterQuery);
			Assert.AreEqual(expectedFilterName, response.Value.FilterName);
		}

		[TestMethod]
		public async Task TestNonExistentBuildHealthFilterFailureAsync()
		{
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			ProjectId expectedProject = new ProjectId("ue6");
			string expectedFilterQuery = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterQueryLength + 1);
			string expectedFilterName = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterNameLength + 1);

			request.FilterProject = expectedProject;
			request.FilterQuery = expectedFilterQuery;
			request.FilterName = expectedFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);

			Assert.IsNotNull(response);
			Assert.IsNull(response.Value);

			Assert.IsInstanceOfType(response.Result, typeof(BadRequestObjectResult));
		}

		[TestMethod]
		public async Task TestAddBuildHealthFilterFailureAsync()
		{
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			ProjectId expectedProject = new ProjectId("ue5");
			string expectedFilterQuery = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterQueryLength + 1);
			string expectedFilterName = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterNameLength + 1);

			request.FilterProject = expectedProject;
			request.FilterQuery = expectedFilterQuery;
			request.FilterName = expectedFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);

			Assert.IsNotNull(response);
			Assert.IsNull(response.Value);

			Assert.IsInstanceOfType(response.Result, typeof(BadRequestObjectResult));
		}

		[TestMethod]
		public async Task TestUpdatedBuildHealthFilterAsync()
		{
			ProjectId project = new ProjectId("ue5");

			// Create initial filter
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			string initialFilterQuery = "SomeCompletePath?isDebug=true";
			string initialFilterName = "NewFilter";

			request.FilterProject = project;
			request.FilterQuery = initialFilterQuery;
			request.FilterName = initialFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);
			Assert.IsNotNull(response);
			Assert.IsNotNull(response.Value);

			// Update previous filter
			BuildHealthFilterUpdateRequest updateRequest = new BuildHealthFilterUpdateRequest();
			string updatedFilterQuery = "SomeCompletePath?isDebug=false";
			string updatedFilterName = "SomeNewFilter";

			updateRequest.FilterQuery = updatedFilterQuery;
			updateRequest.FilterName = updatedFilterName;

			ActionResult<BuildHealthFilterResponse>? updateResponse = await BuildHealthFilterController.UpdateBuildHealthFilterAsync(response.Value.Id, updateRequest);

			Assert.IsNotNull(updateResponse);
			Assert.IsNotNull(updateResponse.Value);
			Assert.AreEqual(updatedFilterQuery, updateResponse.Value.FilterQuery);
			Assert.AreEqual(updatedFilterName, updateResponse.Value.FilterName);
			Assert.AreEqual(response.Value.Id, updateResponse.Value.Id);

			// Update just filter query
			string updatedFilterQuery2 = "SomeCompletePath?isDebug=true&stream=false";
			updateRequest.FilterName = String.Empty;
			updateRequest.FilterQuery = updatedFilterQuery2;

			ActionResult<BuildHealthFilterResponse>? updateResponse2 = await BuildHealthFilterController.UpdateBuildHealthFilterAsync(response.Value.Id, updateRequest);

			Assert.IsNotNull(updateResponse2);
			Assert.IsNotNull(updateResponse2.Value);
			Assert.AreEqual(updatedFilterQuery2, updateResponse2.Value.FilterQuery);
			Assert.AreEqual(updatedFilterName, updateResponse2.Value.FilterName);

			// Update just filter name
			string updatedFilterName2 = "SomeNewFilter2";
			updateRequest.FilterName = updatedFilterName2;
			updateRequest.FilterQuery = String.Empty;

			ActionResult<BuildHealthFilterResponse>? updateResponse3 = await BuildHealthFilterController.UpdateBuildHealthFilterAsync(updateResponse2.Value.Id, updateRequest);

			Assert.IsNotNull(updateResponse3);
			Assert.IsNotNull(updateResponse3.Value);
			Assert.AreEqual(updatedFilterQuery2, updateResponse3.Value.FilterQuery);
			Assert.AreEqual(updatedFilterName2, updateResponse3.Value.FilterName);
		}

		[TestMethod]
		public async Task TestUpdatedBuildHealthFilterFailureAsync()
		{
			ProjectId project = new ProjectId("ue5");

			// Create initial filter
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			string initialFilterQuery = "SomeCompletePath?isDebug=true";
			string initialFilterName = "NewFilter";

			request.FilterProject = project;
			request.FilterQuery = initialFilterQuery;
			request.FilterName = initialFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);
			Assert.IsNotNull(response);
			Assert.IsNotNull(response.Value);

			// Update previous filter
			BuildHealthFilterUpdateRequest updateRequest = new BuildHealthFilterUpdateRequest();
			string updatedFilterQuery = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterQueryLength + 1);
			string updatedFilterName = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterNameLength + 1);

			updateRequest.FilterQuery = updatedFilterQuery;
			updateRequest.FilterName = updatedFilterName;

			ActionResult<BuildHealthFilterResponse>? updateResponse = await BuildHealthFilterController.UpdateBuildHealthFilterAsync(response.Value.Id, updateRequest);
			Assert.IsNotNull(updateResponse);
			Assert.IsNull(updateResponse.Value);

			Assert.IsInstanceOfType(updateResponse.Result, typeof(BadRequestObjectResult));

			// Empty update should obtain nothing
			updateRequest.FilterQuery = String.Empty;
			updateRequest.FilterName = String.Empty;
			ActionResult<BuildHealthFilterResponse>? emptyUpdateResponse = await BuildHealthFilterController.UpdateBuildHealthFilterAsync(response.Value.Id, updateRequest);
			Assert.IsNotNull(emptyUpdateResponse);
			Assert.IsNull(emptyUpdateResponse.Value);
		}

		[TestMethod]
		public async Task TestGetBuildHealthFilterAsync()
		{
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			ProjectId expectedProject = new ProjectId("ue5");
			string expectedFilterQuery = "SomeFilter";
			string expectedFilterName = "SomeName";

			request.FilterProject = expectedProject;
			request.FilterQuery = expectedFilterQuery;
			request.FilterName = expectedFilterName;

			// Test inidvidiaul get
			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);
			Assert.IsNotNull(response);
			Assert.IsNotNull(response.Value);

			ActionResult<BuildHealthFilterResponse>? getResponse = await BuildHealthFilterController.GetBuildHealthFilterAsync(response!.Value!.Id);

			Assert.IsNotNull(getResponse);
			Assert.IsNotNull(getResponse.Value);
			Assert.AreEqual(expectedFilterName, getResponse.Value.FilterName);
			Assert.AreEqual(expectedFilterQuery, getResponse.Value.FilterQuery);
			Assert.AreEqual(response.Value.Id, getResponse.Value.Id);

			// Test project get
			for (int i = 0; i < 4; i++)
			{
				_ = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);
			}

			ActionResult<List<BuildHealthFilterResponse>> results = await BuildHealthFilterController.GetBuildHealthFiltersAsync(expectedProject);

			// Verify all the results are present
			Assert.IsNotNull(results);
			Assert.IsNotNull(results.Value);
			Assert.AreEqual(5, results.Value.Count);
		}

		[TestMethod]
		public async Task TestGetDeleteBuildHealthFilterAsync()
		{
			ProjectId project = new ProjectId("ue5");

			// Create initial filter
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			string initialFilterQuery = "SomeCompletePath?isDebug=true";
			string initialFilterName = "NewFilter";

			request.FilterProject = project;
			request.FilterQuery = initialFilterQuery;
			request.FilterName = initialFilterName;

			ActionResult<BuildHealthFilterResponse>? response = await BuildHealthFilterController.AddBuildHealthFilterAsync(request);
			Assert.IsNotNull(response);
			Assert.IsNotNull(response.Value);

			// Issue delete
			ActionResult deleteResponse = await BuildHealthFilterController.DeleteBuildHealthFiltersAsync(response.Value.Id);
			Assert.IsNotNull(deleteResponse);

			// Verify delete
			ActionResult<BuildHealthFilterResponse>? reentrantGetResponse = await BuildHealthFilterController.GetBuildHealthFilterAsync(response.Value.Id);
			Assert.IsNotNull(reentrantGetResponse);
			Assert.IsNull(reentrantGetResponse.Value);
		}

		[TestMethod]
		public async Task TestOwnershipSemanticsAsync()
		{
			ProjectId project = new ProjectId("ue5");

			// Create initial filter
			BuildHealthFilterAddRequest request = new BuildHealthFilterAddRequest();
			string initialFilterQuery = "SomeCompletePath?isDebug=true";
			string initialFilterName = "NewFilter";

			request.FilterProject = project;
			request.FilterQuery = initialFilterQuery;
			request.FilterName = initialFilterName;

			UserId originalUser = new UserId(BinaryIdUtils.CreateNew());

			IBuildHealthFilter? result = await BuildHealthFilterCollection.AddBuildHealthFilterAsync(originalUser, request, CancellationToken.None);
			Assert.IsNotNull(result);
			Assert.AreEqual(originalUser, result.Owner);

			// Modify filter of other user
			// Update previous filter
			UserId newUser = new UserId(BinaryIdUtils.CreateNew());
			BuildHealthFilterUpdateRequest updateRequest = new BuildHealthFilterUpdateRequest();
			string updatedFilterQuery = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterQueryLength + 1);
			string updatedFilterName = GenerateFailureString(BuildHealthFilterRestrictions.MaxFilterNameLength + 1);

			updateRequest.FilterQuery = updatedFilterQuery;
			updateRequest.FilterName = updatedFilterName;

			IBuildHealthFilter? failedUpdateResult = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(result.Id, newUser, false, updateRequest, CancellationToken.None);
			Assert.IsNull(failedUpdateResult);

			// Delete filter of other user
			bool failedDeleteResult = await BuildHealthFilterCollection.DeleteBuildHealthFilterAsync(result.Id, newUser, false, CancellationToken.None);
			Assert.IsFalse(failedDeleteResult);
		}

		[TestMethod]
		public async Task TestUpdateOwnershipGuardAsync()
		{
			ProjectId project = new ProjectId("ue5");
			UserId owner = new UserId(BinaryIdUtils.CreateNew());
			UserId otherUser = new UserId(BinaryIdUtils.CreateNew());

			// Create a personal filter owned by 'owner'.
			BuildHealthFilterAddRequest personalAdd = new BuildHealthFilterAddRequest { FilterProject = project, FilterQuery = "personal-query", FilterName = "Personal", Personal = true };
			IBuildHealthFilter? personal = await BuildHealthFilterCollection.AddBuildHealthFilterAsync(owner, personalAdd, CancellationToken.None);
			Assert.IsNotNull(personal);
			Assert.IsTrue(personal.IsPersonalFilter);

			// A valid update from a non-owner must be rejected by the data-layer ownership guard (not just request validation).
			IBuildHealthFilter? rejected = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(personal.Id, otherUser, false, new BuildHealthFilterUpdateRequest { FilterName = "Hijacked" }, CancellationToken.None);
			Assert.IsNull(rejected);

			// Even an admin cannot update another user's personal filter; personal filters are owner-only.
			IBuildHealthFilter? adminRejected = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(personal.Id, otherUser, true, new BuildHealthFilterUpdateRequest { FilterName = "AdminHijacked" }, CancellationToken.None);
			Assert.IsNull(adminRejected);

			// The owner can still update their own personal filter.
			IBuildHealthFilter? ownerUpdated = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(personal.Id, owner, false, new BuildHealthFilterUpdateRequest { FilterName = "Renamed" }, CancellationToken.None);
			Assert.IsNotNull(ownerUpdated);
			Assert.AreEqual("Renamed", ownerUpdated.FilterName);
			Assert.IsTrue(ownerUpdated.IsPersonalFilter);

			// Create a shared (global) filter owned by 'owner'.
			BuildHealthFilterAddRequest sharedAdd = new BuildHealthFilterAddRequest { FilterProject = project, FilterQuery = "shared-query", FilterName = "Shared" };
			IBuildHealthFilter? shared = await BuildHealthFilterCollection.AddBuildHealthFilterAsync(owner, sharedAdd, CancellationToken.None);
			Assert.IsNotNull(shared);
			Assert.IsFalse(shared.IsPersonalFilter);

			// A non-owner, non-admin cannot update a shared filter owned by someone else.
			IBuildHealthFilter? sharedRejected = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(shared.Id, otherUser, false, new BuildHealthFilterUpdateRequest { FilterName = "NoAccess" }, CancellationToken.None);
			Assert.IsNull(sharedRejected);

			// An admin can update a shared filter they do not own.
			IBuildHealthFilter? adminUpdated = await BuildHealthFilterCollection.UpdateBuildHealthFilterAsync(shared.Id, otherUser, true, new BuildHealthFilterUpdateRequest { FilterName = "AdminRenamed" }, CancellationToken.None);
			Assert.IsNotNull(adminUpdated);
			Assert.AreEqual("AdminRenamed", adminUpdated.FilterName);
			Assert.IsFalse(adminUpdated.IsPersonalFilter);
		}

		[TestMethod]
		public async Task TestPersonalFilterVisibilityAsync()
		{
			ProjectId project = new ProjectId("ue5");
			UserId userA = new UserId(BinaryIdUtils.CreateNew());
			UserId userB = new UserId(BinaryIdUtils.CreateNew());

			// Shared filter (default IsPersonalFilter == false), owned by userA.
			BuildHealthFilterAddRequest sharedRequest = new BuildHealthFilterAddRequest { FilterProject = project, FilterQuery = "shared-query", FilterName = "Shared" };
			IBuildHealthFilter? shared = await BuildHealthFilterCollection.AddBuildHealthFilterAsync(userA, sharedRequest, CancellationToken.None);
			Assert.IsNotNull(shared);
			Assert.IsFalse(shared.IsPersonalFilter);

			// IsPersonalFilter filter, owned by userA.
			BuildHealthFilterAddRequest personalRequest = new BuildHealthFilterAddRequest { FilterProject = project, FilterQuery = "personal-query", FilterName = "Personal", Personal = true };
			IBuildHealthFilter? personal = await BuildHealthFilterCollection.AddBuildHealthFilterAsync(userA, personalRequest, CancellationToken.None);
			Assert.IsNotNull(personal);
			Assert.IsTrue(personal.IsPersonalFilter);

			// The owner sees both the shared and their personal filter.
			List<IBuildHealthFilter> forOwner = (await BuildHealthFilterCollection.GetBuildHealthFiltersAsync(project, userA, CancellationToken.None)).ToList();
			Assert.AreEqual(2, forOwner.Count);

			// A different user only sees the shared filter, never another user's personal filter.
			List<IBuildHealthFilter> forOther = (await BuildHealthFilterCollection.GetBuildHealthFiltersAsync(project, userB, CancellationToken.None)).ToList();
			Assert.AreEqual(1, forOther.Count);
			Assert.AreEqual(shared.Id, forOther[0].Id);
		}

		private static string GenerateFailureString(int length)
		{
			const string Chunk = "ABCDE";

			if (length <= 0)
			{
				return String.Empty;
			}

			return String.Concat(Enumerable.Repeat(Chunk, (length / Chunk.Length) + 1)).Substring(0, length);
		}
	}
}
