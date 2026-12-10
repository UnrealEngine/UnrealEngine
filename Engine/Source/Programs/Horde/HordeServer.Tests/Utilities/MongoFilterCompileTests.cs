// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Linq.Expressions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;
using MongoDB.Bson.Serialization.Attributes;
using MongoDB.Driver;

namespace HordeServer.Tests.Utilities;

/// <summary>
/// Pins how much work the MongoDB driver does to render filters. A lambda filter that captures a local (<c>x => x.IssueId == issueId</c>)
/// makes the driver's LINQ3 PartialEvaluator compile a DynamicMethod delegate for the captured value on every render, and each of those
/// has to be finalized later. <c>Builders.Filter.Eq(x => x.IssueId, issueId)</c> passes the value directly and compiles nothing.
/// </summary>
[TestClass]
public class MongoFilterCompileTests
{
	class Doc
	{
		[BsonId]
		public ObjectId Id { get; set; }
		public int IssueId { get; set; }
		public string? Name { get; set; }
		public DateTime Time { get; set; }
	}

	static readonly FilterDefinitionBuilder<Doc> s_filter = Builders<Doc>.Filter;

	const int Iterations = 200;

	static BsonDocument Render(FilterDefinition<Doc> filter)
	{
		IBsonSerializer<Doc> serializer = BsonSerializer.LookupSerializer<Doc>();
		return filter.Render(new RenderArgs<Doc>(serializer, BsonSerializer.SerializerRegistry));
	}

	static FilterDefinition<Doc> LambdaFilter(int issueId, string? name)
	{
		Expression<Func<Doc, bool>> expr = x => x.IssueId == issueId && x.Name == name;
		return expr;
	}

	static FilterDefinition<Doc> BuilderFilter(int issueId, string? name)
	{
		return s_filter.Eq(x => x.IssueId, issueId) & s_filter.Eq(x => x.Name, name);
	}

	static long CountCompiledMethods(Func<int, string?, FilterDefinition<Doc>> create, int iterations)
	{
		for (int i = 0; i < Iterations; i++)
		{
			Render(create(i, "warmup"));
		}

		long before = System.Runtime.JitInfo.GetCompiledMethodCount(currentThread: true);
		for (int i = 0; i < iterations; i++)
		{
			Render(create(i, "name" + i));
		}
		return System.Runtime.JitInfo.GetCompiledMethodCount(currentThread: true) - before;
	}

	[TestMethod]
	public void CapturingLambdaCompilesDelegatePerRender()
	{
		// Control: shows the measurement can see the driver compiling delegates, at least one per render
		long compiled = CountCompiledMethods(LambdaFilter, Iterations);
		Console.WriteLine($"Lambda filter: {compiled} methods compiled over {Iterations} renders");
		Assert.IsTrue(compiled >= Iterations);
	}

	[TestMethod]
	public void FilterBuilderCompilesNothingPerRender()
	{
		// A stray lazily compiled method is tolerated, but the count must not scale with the number of renders.
		// The lambda form compiles at least one method per render, so a regression gives at least 100 and 1000 over these runs.
		long small = CountCompiledMethods(BuilderFilter, 100);
		long large = CountCompiledMethods(BuilderFilter, 1000);
		Console.WriteLine($"Builder filter: {small} methods compiled over 100 renders, {large} over 1000 renders");
		Assert.IsTrue(small < 50);
		Assert.IsTrue(large < 50);
	}

	[TestMethod]
	public void FilterBuilderRendersSameBsonAsLambda()
	{
		Assert.IsTrue(Render(LambdaFilter(5, "abc")).ToBson().SequenceEqual(Render(BuilderFilter(5, "abc")).ToBson()));
		Assert.IsTrue(Render(LambdaFilter(5, null)).ToBson().SequenceEqual(Render(BuilderFilter(5, null)).ToBson()));
	}

	[TestMethod]
	public void FilterBuilderRendersSameBsonAsLambdaForIdsAndDates()
	{
		ObjectId id = ObjectId.GenerateNewId();
		DateTime time = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
		int issueId = 7;
		string? name = "abc";

		Expression<Func<Doc, bool>> expr = x => x.Id == id && x.IssueId == issueId && x.Name == name && x.Time == time;
		FilterDefinition<Doc> lambda = expr;
		FilterDefinition<Doc> builder = s_filter.Eq(x => x.Id, id) & s_filter.Eq(x => x.IssueId, issueId) & s_filter.Eq(x => x.Name, name) & s_filter.Eq(x => x.Time, time);
		Assert.IsTrue(Render(lambda).ToBson().SequenceEqual(Render(builder).ToBson()));
	}
}
