// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde.Issues;

using HordeServer.Issues;
using MongoDB.Bson;
using MongoDB.Bson.Serialization;

namespace HordeServer.Tests.Issues
{
	[TestClass]
	[Ignore]
	public class IssueGroupingRulesTests
	{
		[TestMethod]
		public void GroupingRulesBsonDocumentSerialization()
		{
			// ------------------------------------------------------------------------------------------------------------
			// Required Setup
			// Force the static constructor of IssueCollection to run so that the setup for MongoDB to be able to serialize our classes is done
			// This part is usually run when anyone creates an IssueCollection class which we won't do in this test.
			System.Runtime.CompilerServices.RuntimeHelpers.RunClassConstructor(typeof(IssueCollection).TypeHandle);
			// ------------------------------------------------------------------------------------------------------------

			// Test DefaultGroupingRules
			IIssueGroupingRules defaultGroupingRules = DefaultIssueGroupingRules.Instance;
			IssueCollection.IssueFingerprintDocument defaultDocumentInstance = new IssueCollection.IssueFingerprintDocument(new NewIssueFingerprint("Test Default", "Test Default Template Summary", "...", defaultGroupingRules));
			Assert.IsNotNull(defaultDocumentInstance);

			// Test CustomizableGroupingRules
			IIssueGroupingRules customGroupingRules = new CustomizableIssueGroupingRules();
			IssueCollection.IssueFingerprintDocument customDocumentInstance = new IssueCollection.IssueFingerprintDocument(new NewIssueFingerprint("Test Custom", "Test Custom Template Summary", "...", customGroupingRules));
			Assert.IsNotNull(customDocumentInstance);

			byte[] defaultDocumentBson = defaultDocumentInstance.ToBson();
			byte[] customDocumentBson = customDocumentInstance.ToBson();

			string readableDefaultDocumentBson = BsonSerializer.Deserialize<BsonDocument>(defaultDocumentBson).ToString();
			string readableCustomDocumentBson = BsonSerializer.Deserialize<BsonDocument>(customDocumentBson).ToString();

			Console.WriteLine(readableDefaultDocumentBson); // Debug Output
			Console.WriteLine(readableCustomDocumentBson); // Debug Output

			Assert.AreEqual("{ \"Type\" : \"Test Default\", \"inc\" : [], \"exc\" : [], \"met\" : [], \"fl2\" : \"...\", \"summary\" : \"Test Default Template Summary\" }", readableDefaultDocumentBson);
			Assert.AreEqual("{ \"Type\" : \"Test Custom\", \"inc\" : [], \"exc\" : [], \"met\" : [], \"fl2\" : \"...\", \"gr\" : { \"_t\" : \"c\", \"DefaultRule\" : 0, \"SpanRule\" : 6 }, \"summary\" : \"Test Custom Template Summary\" }", readableCustomDocumentBson);

			// Test deserializing without the new GroupingRule field
			string noGroupingRulesStr = "{ \"Type\" : \"Old Issue\", \"inc\" : [], \"exc\" : [], \"met\" : [], \"fl2\" : \"...\", \"summary\" : \"Old Template Summary\" }";
			IssueCollection.IssueFingerprintDocument deserializedNoGroupingRules = BsonSerializer.Deserialize<IssueCollection.IssueFingerprintDocument>(noGroupingRulesStr);
			Assert.IsNotNull(deserializedNoGroupingRules);

			// Test re-serializing an old issue that did not have GroupingRules
			byte[] noGroupingRulesBson = deserializedNoGroupingRules.ToBson();

			string readableNoGroupingRulesBson = BsonSerializer.Deserialize<BsonDocument>(noGroupingRulesBson).ToString();

			Console.WriteLine(readableNoGroupingRulesBson); // Debug Output

			Assert.AreEqual("{ \"Type\" : \"Old Issue\", \"inc\" : [], \"exc\" : [], \"met\" : [], \"fl2\" : \"...\", \"summary\" : \"Old Template Summary\" }", readableNoGroupingRulesBson);
		}

		[TestMethod]
		public void GroupingRulesJsonDocumentSerialization()
		{
			// Test DefaultGroupingRules
			IIssueGroupingRules defaultGroupingRules = DefaultIssueGroupingRules.Instance;
			IssueFingerprint defaultFingerprintInstance = new IssueFingerprint();
			Assert.IsNotNull(defaultFingerprintInstance);
			defaultFingerprintInstance.GroupingRules = defaultGroupingRules;

			// Test CustomizableGroupingRules
			IIssueGroupingRules customGroupingRules = new CustomizableIssueGroupingRules();
			IssueFingerprint customFingerprintInstance = new IssueFingerprint();
			Assert.IsNotNull(customFingerprintInstance);
			customFingerprintInstance.GroupingRules = customGroupingRules;

			string defaultFingerprintJson = JsonSerializer.Serialize(defaultFingerprintInstance, IssueFingerprint.JsonSerializerOptions);
			string customFingerprintJson = JsonSerializer.Serialize(customFingerprintInstance, IssueFingerprint.JsonSerializerOptions);
			Assert.AreNotEqual(defaultFingerprintJson, customFingerprintJson);

			string expectedDefault = "{\"type\":\"None\",\"summary\":\"\",\"rejectKeys\":null,\"filter\":\"...\",\"groupingRules\":{\"$type\":\"d\"}}";
			string expectedCustom = "{\"type\":\"None\",\"summary\":\"\",\"rejectKeys\":null,\"filter\":\"...\",\"groupingRules\":{\"$type\":\"c\",\"DefaultRule\":0,\"SpanRule\":6}}";

			Console.WriteLine(defaultFingerprintJson); // Debug Output
			Console.WriteLine(customFingerprintJson); // Debug Output

			Assert.AreEqual(expectedDefault, defaultFingerprintJson);
			Assert.AreEqual(expectedCustom, customFingerprintJson);

			// Test deserializing without the new GroupingRule field
			string noGroupingRulesStr = "{\"type\":\"None\",\"summary\":\"\",\"rejectKeys\":null,\"filter\":\"...\"}";

			IssueFingerprint? deserializedNoGroupingRules = JsonSerializer.Deserialize<IssueFingerprint>(noGroupingRulesStr);
			Assert.IsNotNull(deserializedNoGroupingRules);

			// Test re-serializing an old issue that did not have GroupingRules
			string noGroupingRulesJson = JsonSerializer.Serialize(deserializedNoGroupingRules, IssueFingerprint.JsonSerializerOptions);

			Assert.AreEqual(expectedDefault, noGroupingRulesJson);
		}
	}
}
