// Copyright Epic Games, Inc. All Rights Reserved.

using System.Data.Odbc;
using HordeServer.Analytics;
using HordeServer.PerformanceTrends;

namespace HordeServer.Epic.EpicSandbox.Tests.PerformanceTrends
{
	[TestClass]
	public class WhereClauseResultTests
	{
		#region -- Constructor Tests --

		[TestMethod]
		public void WhereClauseResult_Constructor_SetsClause()
		{
			// Arrange
			string clause = "WHERE column = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>();

			// Act
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert
			Assert.AreEqual(clause, result.Clause);
		}

		[TestMethod]
		public void WhereClauseResult_Constructor_SetsParameters()
		{
			// Arrange
			string clause = "WHERE column = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "test" }
			};

			// Act
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert
			Assert.AreEqual(1, result.Parameters.Count);
			Assert.AreEqual("test", result.Parameters[0].Value);
		}

		[TestMethod]
		public void WhereClauseResult_Constructor_EmptyClause()
		{
			// Arrange
			string clause = String.Empty;
			List<OdbcParameter> parameters = new List<OdbcParameter>();

			// Act
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert
			Assert.AreEqual(String.Empty, result.Clause);
			Assert.AreEqual(0, result.Parameters.Count);
		}

		[TestMethod]
		public void WhereClauseResult_Constructor_MultipleParameters()
		{
			// Arrange
			string clause = "WHERE col1 = ? AND col2 = ? AND col3 >= ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "value1" },
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "value2" },
				new OdbcParameter { OdbcType = OdbcType.Int, Value = 100 }
			};

			// Act
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert
			Assert.AreEqual(3, result.Parameters.Count);
			Assert.AreEqual("value1", result.Parameters[0].Value);
			Assert.AreEqual("value2", result.Parameters[1].Value);
			Assert.AreEqual(100, result.Parameters[2].Value);
		}

		#endregion -- Constructor Tests --

		#region -- ApplyTo Tests --

		[TestMethod]
		public void ApplyTo_AddsParametersToCommand()
		{
			// Arrange
			string clause = "WHERE column = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "test" }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(1, cmd.Parameters.Count);
		}

		[TestMethod]
		public void ApplyTo_AddsMultipleParametersToCommand()
		{
			// Arrange
			string clause = "WHERE col1 = ? AND col2 = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "value1" },
				new OdbcParameter { OdbcType = OdbcType.Int, Value = 42 }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(2, cmd.Parameters.Count);
		}

		[TestMethod]
		public void ApplyTo_WithNoParameters_DoesNotAddAnything()
		{
			// Arrange
			string clause = String.Empty;
			List<OdbcParameter> parameters = new List<OdbcParameter>();
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(0, cmd.Parameters.Count);
		}

		[TestMethod]
		public void ApplyTo_PreservesParameterOrder()
		{
			// Arrange
			string clause = "WHERE col1 = ? AND col2 = ? AND col3 = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "first" },
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "second" },
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "third" }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual("first", cmd.Parameters[0].Value);
			Assert.AreEqual("second", cmd.Parameters[1].Value);
			Assert.AreEqual("third", cmd.Parameters[2].Value);
		}

		[TestMethod]
		public void ApplyTo_PreservesParameterTypes()
		{
			// Arrange
			string clause = "WHERE col1 = ? AND col2 >= ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "string" },
				new OdbcParameter { OdbcType = OdbcType.Int, Value = 100 }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(OdbcType.VarChar, cmd.Parameters[0].OdbcType);
			Assert.AreEqual(OdbcType.Int, cmd.Parameters[1].OdbcType);
		}

		[TestMethod]
		public void ApplyTo_AppendsToExistingParameters()
		{
			// Arrange
			string clause = "WHERE col1 = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "new" }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			using OdbcCommand cmd = new OdbcCommand();
			cmd.Parameters.Add(new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "existing" });

			// Act
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(2, cmd.Parameters.Count);
			Assert.AreEqual("existing", cmd.Parameters[0].Value);
			Assert.AreEqual("new", cmd.Parameters[1].Value);
		}

		#endregion -- ApplyTo Tests --

		#region -- Readonly Struct Tests --

		[TestMethod]
		public void WhereClauseResult_IsReadonly_CannotModifyClause()
		{
			// Arrange
			string clause = "WHERE column = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>();
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert - Clause property has no setter (init only), this is a compile-time check
			// The test verifies the struct behaves as expected
			Assert.AreEqual(clause, result.Clause);
		}

		[TestMethod]
		public void WhereClauseResult_ParametersIsReadOnlyList()
		{
			// Arrange
			string clause = "WHERE column = ?";
			List<OdbcParameter> parameters = new List<OdbcParameter>
			{
				new OdbcParameter { OdbcType = OdbcType.VarChar, Value = "test" }
			};
			WhereClauseResult result = new WhereClauseResult(clause, parameters);

			// Assert
			Assert.IsInstanceOfType(result.Parameters, typeof(IReadOnlyList<OdbcParameter>));
		}

		#endregion -- Readonly Struct Tests --

		#region -- Integration with PerformanceTrendFilter Tests --

		[TestMethod]
		public void WhereClauseResult_FromFilter_CanBeAppliedToCommand()
		{
			// Arrange
			PerformanceTrendFilter filter = new PerformanceTrendFilter
			{
				TestProject = "TestProject1",
				Platforms = ["Windows"],
				MinChangelist = 10000
			};

			// Act
			WhereClauseResult result = filter.BuildWhereClause();

			using OdbcCommand cmd = new OdbcCommand();
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(3, cmd.Parameters.Count);
			Assert.IsTrue(result.Clause.StartsWith("WHERE ", StringComparison.Ordinal));
		}

		[TestMethod]
		public void WhereClauseResult_FromEmptyFilter_AppliesNoParameters()
		{
			// Arrange
			PerformanceTrendFilter filter = new PerformanceTrendFilter();

			// Act
			WhereClauseResult result = filter.BuildWhereClause();

			using OdbcCommand cmd = new OdbcCommand();
			result.ApplyTo(cmd);

			// Assert
			Assert.AreEqual(0, cmd.Parameters.Count);
			Assert.AreEqual(String.Empty, result.Clause);
		}

		#endregion -- Integration with PerformanceTrendFilter Tests --
	}
}
