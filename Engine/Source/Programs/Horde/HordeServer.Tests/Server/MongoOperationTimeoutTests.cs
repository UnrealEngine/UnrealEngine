// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.AspNetCore.Http;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Driver;

namespace HordeServer.Tests.Server;

/// <summary>
/// Tests for the database time limit applied by <see cref="MongoOperationComments"/>. Not parallelized, since the
/// configuration is static.
/// </summary>
[TestClass]
[DoNotParallelize]
public sealed class MongoOperationTimeoutTests
{
	static readonly TimeSpan s_timeout = TimeSpan.FromMinutes(5.0);

	readonly HttpContextAccessor _httpContextAccessor = new HttpContextAccessor();
	DatabaseTimeoutConfig? _config;

	[TestInitialize]
	public void Setup()
	{
		_config = new DatabaseTimeoutConfig { Mode = DatabaseTimeoutMode.Enforce, Timeout = s_timeout };
		MongoOperationComments.Configure(_httpContextAccessor);
		MongoOperationComments.ConfigureDatabaseTimeout(() => _config);
	}

	[TestCleanup]
	public void Cleanup()
	{
		MongoOperationComments.ConfigureDatabaseTimeout(null);
		MongoOperationComments.Configure(new HttpContextAccessor());
	}

	void SetRequest()
		=> _httpContextAccessor.HttpContext = new DefaultHttpContext();

	[TestMethod]
	public void ReadOperationsGetMaxTimeInRequest()
	{
		SetRequest();

		Assert.AreEqual(s_timeout, MongoOperationComments.Stamp((FindOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
		Assert.AreEqual(s_timeout, MongoOperationComments.Stamp((AggregateOptions?)null)?.MaxTime);
		Assert.AreEqual(s_timeout, MongoOperationComments.Stamp((CountOptions?)null)?.MaxTime);
		Assert.AreEqual(s_timeout, MongoOperationComments.Stamp((DistinctOptions?)null)?.MaxTime);
		Assert.AreEqual(s_timeout, MongoOperationComments.Stamp((EstimatedDocumentCountOptions?)null)?.MaxTime);
	}

	[TestMethod]
	public void FindAndModifyGetsNoMaxTime()
	{
		SetRequest();

		Assert.IsNull(MongoOperationComments.Stamp((FindOneAndDeleteOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
		Assert.IsNull(MongoOperationComments.Stamp((FindOneAndReplaceOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
		Assert.IsNull(MongoOperationComments.Stamp((FindOneAndUpdateOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
	}

	[TestMethod]
	public void ExplicitMaxTimeIsPreserved()
	{
		SetRequest();

		FindOptions<BsonDocument, BsonDocument> options = new FindOptions<BsonDocument, BsonDocument> { MaxTime = TimeSpan.FromSeconds(10.0) };
		Assert.AreEqual(TimeSpan.FromSeconds(10.0), MongoOperationComments.Stamp(options)?.MaxTime);
	}

	[TestMethod]
	public void NoMaxTimeWithoutRequest()
	{
		_httpContextAccessor.HttpContext = null;

		Assert.IsNull(MongoOperationComments.Stamp((FindOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
		Assert.IsNull(MongoOperationComments.Stamp((AggregateOptions?)null)?.MaxTime);
	}

	[TestMethod]
	public void NoMaxTimeWhenOffOrNotLoaded()
	{
		SetRequest();

		_config = new DatabaseTimeoutConfig { Mode = DatabaseTimeoutMode.Off, Timeout = s_timeout };
		Assert.IsNull(MongoOperationComments.Stamp((FindOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);

		_config = null;
		Assert.IsNull(MongoOperationComments.Stamp((FindOptions<BsonDocument, BsonDocument>?)null)?.MaxTime);
	}
}
