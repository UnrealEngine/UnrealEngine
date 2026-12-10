// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UnrealPackageTool.h"

#include "AssetRegistry/AssetRegistryState.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Logging/StructuredLog.h"
#include "Misc/ScopeExit.h"
#include "Serialization/StructuredArchiveFormatter.h"
#include "Serialization/Formatters/JsonArchiveOutputFormatter.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "SQLiteDatabase.h"
#include "SQLiteTypes.h"

// Undefine legacy macro that conflicts with function names in CLI11
#undef check

THIRD_PARTY_INCLUDES_START
#include "CLI/CLI.hpp"
THIRD_PARTY_INCLUDES_END

namespace UE::PackageTool
{

enum class EOutputType
{
	Stdout,
	File,
	Directory
};

class FSubcommand_AssetRegistry : public FSubcommand
{
	FSharedParameters* Shared = nullptr;

	// Path to input asset registry state as a .bin file
	// Some subcommands alllow multiple inputs 
	TArray<FString> BinInput;

	// Path to .ucookmeta input file
	// Some subcommands alllow multiple inputs 
	// TODO: Determine if this is useful for SQLite mode
	// TArray<FString> CookMetaInput;

	EOutputType OutputType = EOutputType::Stdout;
	// Path to output file or directory
	FString OutputPath;

	bool bDump = false;

	struct FPrintOptions
	{
		bool bAssetNames = false;
		bool bTags = false;
	} PrintOptions;;

	struct FSQLiteOptions
	{
		bool bUpdate = false;
	} SQLiteOptions;

	struct FExportOptions
	{
		// On-disk / on-stream record format.
		//   NDJSON -- one compact JSON object per line; mongoimport ingests it directly.
		//   CSV    -- Postgres COPY (FORMAT csv)-ready typed columns, so a \copy ingests it directly.
		enum class EFormat 
		{
			Ndjson,
			Csv
		};
		EFormat Format = EFormat::Ndjson;

		// Which datasets to emit. The default (--out-dir) writes all three, one file each. Single-table
		// mode (--table with --out-file/--stdout) emits exactly one dataset, so the stream can pipe
		// straight into a single loader invocation (psql \copy / mongoimport).
		enum class ETable
		{
			Assets,
			Packages,
			PackageDeps
		};
		bool bSingleTable = false;
		ETable Table = ETable::Assets;
	} ExportOptions;

	struct FDumpOptions
	{
		bool bAll = false;
		bool bByObjectPath = false;
		bool bByPackageName = false;
		bool bByPath = false;
		bool bByClass = false;
		bool bByTag = false;
		bool bAssetTags = false;
		bool bDependencies = false;
		bool bDependencyDetails = false;
		bool bLegacyDependencies = false;
		bool bPackageData = false;
		bool bAssetBundles = false;
	} DumpOptions;

	virtual void RegisterSubcommand(FSharedParameters* InShared, CLI::App* App) override;
	FResult Main_Print();
	FResult Main_SQLite();
	FResult Main_Export();
#if ASSET_REGISTRY_STATE_DUMPING_ENABLED
	FResult Main_Dump();
#endif // ASSET_REGISTRY_STATE_DUMPING_ENABLED

	// Main_SQLite pieces
	void ApplyDatabasePragmas(FSQLiteDatabase& DB);
	void EnsureSchema(FSQLiteDatabase& DB);
	FResult ImportAssetRegistryBin(FSQLiteDatabase& DB, const FString& BinInputPath);

	// SQLite helpers
	[[nodiscard]] TResult<FSQLitePreparedStatement> PrepareStatement(FSQLiteDatabase& DB, const TCHAR* Statement);

	// Execute a prepared statement and fetch no results. DB is the database the statement belongs to; its
	// GetLastError() is attached to a FailedToExecuteStatement error on failure.
	template<typename... ParameterTypes>
	[[nodiscard]] FResult Execute0(FSQLiteDatabase& DB, FSQLitePreparedStatement& Statement, ParameterTypes&&... ParameterValues);
	// Execute a prepared statement and fetch a single result. DB is as for Execute0.
	template<typename ReturnType, typename... ParameterTypes>
	[[nodiscard]] TResult<ReturnType> Execute1(FSQLiteDatabase& DB, FSQLitePreparedStatement& Statement, ParameterTypes&&... ParameterValues);

	// Helper to create output files. Filename will be used when the output type is directory
	[[nodiscard]] TResult<FOutput> CreateOutput(FStringView Filename);

	[[nodiscard]] static TResult<FAssetRegistryState> LoadAssetRegistryState(const TCHAR* Path);
};

void FSubcommand_AssetRegistry::RegisterSubcommand(FSharedParameters* InShared, CLI::App* App)
{
	Shared = InShared;
	CLI::App* Sub = App->add_subcommand("AssetRegistry", "Read asset registry bin/cache files and modify or output that data");

	auto AddInputGroup = [this](CLI::App* To)
	{
		CLI::Option_group* InputGroup = To->add_option_group("Input", "Where to get asset registry data data from");
		InputGroup->require_option(1, 1);
		InputGroup->add_option("--bin",
			"Path to a .bin file containing a saved asset registry, e.g. the output DevelopmentAssetRegistry.bin file from the cooker")
			->each([this](const std::string& s) 
			{
				BinInput.Reset();
				BinInput.Emplace(ConvertPathParameter(s));
			});
	};

	auto AddOutputGroup = [this](CLI::App* To)
	{ 
		CLI::Option_group* OutputGroup = To->add_option_group("Output", "Where to write output data to");
		// CLI::Option_group* OutputGroup = Sub->add_option_group("Output",);
		OutputGroup->require_option(1, 1);
		OutputGroup->add_option("--out-file,-o", "Write all output to the destination file")
			->each([this](const std::string& s) 
			{
				OutputType = EOutputType::File;
				OutputPath = ConvertPathParameter(s); 
			});
		OutputGroup->add_option("--out-dir", "Write all output to files in the destination directory")
			->each([this](const std::string& s) 
			{
				OutputType = EOutputType::Directory;
				OutputPath = ConvertPathParameter(s); 
			});
	};

	CLI::App* Sub_Print = Sub->add_subcommand("Print", "Print out some data from the asset registry")
		->final_callback(WrapResult([this]{ return Main_Print(); }));
	Sub_Print->add_flag("--asset-names", PrintOptions.bAssetNames, "Print all asset names");
	Sub_Print->add_flag("--tags", PrintOptions.bTags, "Print all known asset registry tags");
	Sub_Print->require_option();
	AddInputGroup(Sub_Print);
	AddOutputGroup(Sub_Print);

	{ 
		CLI::App* Sub_SQLite = Sub->add_subcommand("SQLite", "Create or update an sqlite database with asset registry data")
			->final_callback(WrapResult([this]{ return Main_SQLite(); }))
			->footer("Note that this is an experimental feature and the table structure of the database is subject to change.");

		CLI::Option_group* InputGroup = Sub_SQLite->add_option_group("Input", "Where to get asset registry data data from");
		InputGroup->require_option();
		InputGroup->add_option("--bin,-b",
			"Path to a .bin file containing a saved asset registry, e.g. the output DevelopmentAssetRegistry.bin file from the cooker")
			->multi_option_policy(CLI::MultiOptionPolicy::TakeAll)
			->each([this](const std::string& s) { BinInput.Emplace(ConvertPathParameter(s)); });
		// InputGroup->add_option("--cookmeta,-c", "Path to a .ucookmeta file containing additional information about assets (e.g. compressed sizes)")
		// 	->each([this](const std::string& s) 
		// 	{
		// 		CookMetaInput.Emplace(ConvertPathParameter(s)); 
		// 	});
		
		Sub_SQLite->add_option("--out-file,-o", "Output file for the database")
			->required()
			->each([this](const std::string& s) 
			{
				OutputType = EOutputType::File;
				OutputPath = ConvertPathParameter(s); 
			});
		Sub_SQLite->add_flag("--update,-u", SQLiteOptions.bUpdate, "Update the database rather than overwriting it");
	}

	{
		CLI::App* Sub_Export = Sub->add_subcommand("Export",
			"Export normalized asset registry data (assets, packages, package_deps) for ingest into an "
			"external database such as PostgreSQL or MongoDB. Writes one file per table to a directory, "
			"or a single table to a file/stdout so it can be piped straight into a loader.")
			->final_callback(WrapResult([this]{ return Main_Export(); }));

		// Single .bin input, same shape as the Print/Dump single-input lambda.
		CLI::Option_group* InputGroup = Sub_Export->add_option_group("Input", "Where to get asset registry data from");
		InputGroup->require_option(1, 1);
		InputGroup->add_option("--bin,-b",
			"Path to a .bin file containing a saved asset registry, e.g. the DevelopmentAssetRegistry.bin file from the cooker")
			->each([this](const std::string& s)
			{
				BinInput.Reset();
				BinInput.Emplace(ConvertPathParameter(s));
			});

		// Output destination: exactly one of a directory (all tables, one file each) or a single-table
		// sink (a file, or stdout for piping into a loader).
		CLI::Option_group* OutputGroup = Sub_Export->add_option_group("Output", "Where to write the exported data");
		OutputGroup->require_option(1, 1);
		CLI::Option* OutDirOpt = OutputGroup->add_option("--out-dir,-o",
			"Directory to write one file per table (assets, packages, package_deps)")
			->each([this](const std::string& s)
			{
				OutputType = EOutputType::Directory;
				OutputPath = ConvertPathParameter(s);
			});
		CLI::Option* OutFileOpt = OutputGroup->add_option("--out-file",
			"Write a single table (chosen with --table) to this file")
			->each([this](const std::string& s)
			{
				OutputType = EOutputType::File;
				OutputPath = ConvertPathParameter(s);
			});
		// --stdout needs no callback: the default OutputType is already Stdout. Belonging to the
		// require-one group is what makes "no destination given" an error.
		CLI::Option* StdoutOpt = OutputGroup->add_flag("--stdout",
			"Write a single table (chosen with --table) to stdout, e.g. for piping into psql \\copy or mongoimport");

		// Table selector for the single-table sinks; mutually exclusive with the all-tables directory mode.
		CLI::Option* TableOpt = Sub_Export->add_option("--table",
			"Which single table to emit: packages | assets | package_deps")
			->check(CLI::IsMember({"packages", "assets", "package_deps"}))
			->each([this](const std::string& s)
			{
				ExportOptions.bSingleTable = true;
				if (s == "packages")
				{
					ExportOptions.Table = FExportOptions::ETable::Packages;
				}
				else if (s == "package_deps")
				{
					ExportOptions.Table = FExportOptions::ETable::PackageDeps;
				}
				else
				{
					ExportOptions.Table = FExportOptions::ETable::Assets;
				}
			});
		OutFileOpt->needs(TableOpt);
		StdoutOpt->needs(TableOpt);
		TableOpt->excludes(OutDirOpt);

		Sub_Export->add_option("--format",
			"Output record format: 'ndjson' (one JSON object per line; mongoimport-ready) or 'csv' "
			"(Postgres COPY-ready typed columns)")
			->default_str("ndjson")
			->check(CLI::IsMember({"ndjson", "csv"}))
			->each([this](const std::string& s)
			{
				ExportOptions.Format = (s == "csv") ? FExportOptions::EFormat::Csv : FExportOptions::EFormat::Ndjson;
			});
	}

#if ASSET_REGISTRY_STATE_DUMPING_ENABLED
	CLI::App* Sub_Dump = Sub->add_subcommand("Dump", "Dump the complete asset registry")
		->final_callback(WrapResult([this]{ return Main_Dump(); }));
	AddInputGroup(Sub_Dump);
	AddOutputGroup(Sub_Dump);

	Sub_Dump->add_flag("--all", DumpOptions.bAll,"Output all information in the asset registry");
	Sub_Dump->add_flag("--by-object-path", DumpOptions.bByObjectPath,"Output the path of each asset in the asset registry");
	Sub_Dump->add_flag("--by-package-name", DumpOptions.bByPackageName, "Output each asset in the asset registry grouped by package name");
	Sub_Dump->add_flag("--by-path", DumpOptions.bByPath, "Output each asset in the asset registry grouped by package path (package name without everything past the last /)");
	Sub_Dump->add_flag("--by-class", DumpOptions.bByClass,"Output each asset in the asset registry grouped by class");
	Sub_Dump->add_flag("--by-tag", DumpOptions.bByTag,"Output each asset in the asset registry grouped by asset tag (i.e. assets may appear more than once)");
	Sub_Dump->add_flag("--asset-tags", DumpOptions.bAssetTags,"Output each asset in the asset registry and the tags it has");
	Sub_Dump->add_flag("--dependencies", DumpOptions.bDependencies, "Output each dependency node in the asset registry without listing all dependencies from it");
	Sub_Dump->add_flag("--dependency-details", DumpOptions.bDependencyDetails,"Output each dependency node in the asset registry and list all basic dependencies from it");
	Sub_Dump->add_flag("--legacy-dependencies", DumpOptions.bLegacyDependencies, "Output each dependency node in the asset registry and list all detailed dependencies from it");
	Sub_Dump->add_flag("--package-data", DumpOptions.bPackageData,"Output information about each package file in the asset registry");
	Sub_Dump->add_flag("--asset-bundles", DumpOptions.bAssetBundles,"Output the contents of each asset bundle in the asset registry");
#endif // ASSET_REGISTRY_STATE_DUMPING_ENABLED
}

TResult<FOutput> FSubcommand_AssetRegistry::CreateOutput(FStringView Filename)
{
	IFileManager& FM = IFileManager::Get();
	TUniquePtr<FArchive> Output;
	FString AttemptedPath = OutputPath;
	switch (OutputType)
	{
	case EOutputType::Stdout:
		// Export's stdout sink streams data into a DB loader, so emit raw UTF-8 (see FArchiveStdOut).
		Output.Reset(new FArchiveStdOut(/*bBinaryUtf8*/ true));
		break;
	case EOutputType::File:
		{
			Output.Reset(FM.CreateFileWriter(*OutputPath));
		}
		break;
	case EOutputType::Directory:
		{
			if (!FM.DirectoryExists(*OutputPath))
			{
				if (!FM.MakeDirectory(*OutputPath, true))
				{
					return MakeError(Errors::FileIOError(EFileOperation::MakeDirectory, OutputPath));
				}
			}

			TStringBuilder<512> FilePath;
			FPathViews::Append(FilePath, OutputPath, Filename);
			AttemptedPath = FString(*FilePath);
			Output.Reset(FM.CreateFileWriter(*FilePath));
		}
		break;
	}

	if (!Output.Get())
	{
		return MakeError(Errors::FileIOError(EFileOperation::OpenForWrite, MoveTemp(AttemptedPath)));
	}

	return MakeValue(FOutput{ MoveTemp(Output) });
}

TResult<FAssetRegistryState> FSubcommand_AssetRegistry::LoadAssetRegistryState(const TCHAR* Path)
{
	FAssetRegistryState State;
	FAssetRegistryLoadOptions LoadOptions;
	LoadOptions.ParallelWorkers = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	FAssetRegistryVersion::Type Version = FAssetRegistryVersion::PreVersioning;
	if (Path && *Path != '\0')
	{
		if (!FAssetRegistryState::LoadFromDisk(Path, LoadOptions, State, &Version))
		{
			return MakeError(Errors::FailedToLoadAssetRegistry(FString(Path)));
		}
	}

	return MakeValue(MoveTemp(State));
}

TResult<FSQLitePreparedStatement> FSubcommand_AssetRegistry::PrepareStatement(FSQLiteDatabase& DB, const TCHAR* Statement)
{
	FSQLitePreparedStatement Prepared;
	if (!Prepared.Create(DB, Statement))
	{
		return MakeError(Errors::FailedToCreatePreparedStatement(FString(Statement), DB.GetLastError()));
	}
	return MakeValue(MoveTemp(Prepared));
}

template<typename... ParameterTypes>
FResult FSubcommand_AssetRegistry::Execute0(FSQLiteDatabase& DB, FSQLitePreparedStatement& Statement, ParameterTypes&&... ParameterValues)
{
	Statement.Reset();
	Statement.ClearBindings();

	int32 i = 1;
	VisitTupleElements([&](auto&& Param)
	{
		Statement.SetBindingValueByIndex(i++, Forward<decltype(Param)>(Param));
	}, MakeTuple(Forward<ParameterTypes>(ParameterValues)...));

	const bool bSuccess = Statement.Execute();
	if (!bSuccess)
	{
		return MakeError(Errors::FailedToExecuteStatement(DB.GetLastError()));
	}
	return MakeValue();
}
template<typename ReturnType, typename... ParameterTypes>
TResult<ReturnType> FSubcommand_AssetRegistry::Execute1(FSQLiteDatabase& DB, FSQLitePreparedStatement& Statement, ParameterTypes&&... ParameterValues)
{
	Statement.Reset();
	Statement.ClearBindings();

	int32 i = 1;
	VisitTupleElements([&](auto&& Param)
	{
		Statement.SetBindingValueByIndex(i++, Forward<decltype(Param)>(Param));
	}, MakeTuple(Forward<ParameterTypes>(ParameterValues)...));

	ReturnType ReturnValue = {};
	bool bExecuted = false;
	const bool bSuccess = 0 != Statement.Execute([&](const FSQLitePreparedStatement& Stmt)
	{
		bExecuted = true;
		Stmt.GetColumnValueByIndex(0, ReturnValue);
		return ESQLitePreparedStatementExecuteRowResult::Stop;
	});
	if (!bSuccess)
	{
		return MakeError(Errors::FailedToExecuteStatement(DB.GetLastError()));
	}
	checkf(bExecuted, TEXT("Expected a result from SQLite statement"));
	return MakeValue(MoveTemp(ReturnValue));
}

FResult FSubcommand_AssetRegistry::Main_SQLite()
{
	// Re-enable some logging since we aren't using stdout
	FSelfRegisteringExec::StaticExec(nullptr, TEXT("log reset"), *GLog);

	IFileManager& FM = IFileManager::Get();
	if (!SQLiteOptions.bUpdate && FM.FileExists(*OutputPath))
	{
		FM.Delete(*OutputPath);
	}

	FSQLiteDatabase DB;
	DB.Open(*OutputPath);

	if (!DB.IsValid())
	{
		return MakeError(Errors::FailedToOpenDatabase(OutputPath, DB.GetLastError()));
	}

	ON_SCOPE_EXIT
	{
		DB.Close();
	};

	ApplyDatabasePragmas(DB);
	EnsureSchema(DB);

	for (const FString& BinInputPath : BinInput)
	{
		FResult Result = ImportAssetRegistryBin(DB, BinInputPath);
		if (Result.HasError())
		{
			return MakeError(Result.StealError());
		}
	}

	return MakeValue();
}

void FSubcommand_AssetRegistry::ApplyDatabasePragmas(FSQLiteDatabase& DB)
{
	int64 CacheSize = 0;
	{ 
		FSQLitePreparedStatement Cache = DB.PrepareStatement(TEXT("PRAGMA page_size;"));
		Cache.Step();
		Cache.GetColumnValueByIndex(0, CacheSize);
	}
	UE_LOGFMT(LogUnrealPackageTool, Display, "Existing page size: {Result}", CacheSize);
	if (CacheSize != 65536) 
	{
		DB.Execute(TEXT("PRAGMA page_size=65536; VACUUM;"));
		FSQLitePreparedStatement Cache = DB.PrepareStatement(TEXT("PRAGMA page_size;"));
		Cache.Step();
		Cache.GetColumnValueByIndex(0, CacheSize);
		UE_LOGFMT(LogUnrealPackageTool, Display, "New page size: {Result}", CacheSize);
	}

	// don't bother waiting for disk to flush (let the OS handle it)
	DB.Execute(TEXT("PRAGMA synchronous=OFF;"));
	// 1000 page cache
	DB.Execute(TEXT("PRAGMA cache_size=1000;"));
	// hold the file lock the whole time.
	DB.Execute(TEXT("PRAGMA locking_mode=EXCLUSIVE;"));
	// Temporary tables are in memory only
	DB.Execute(TEXT("PRAGMA temp_store=MEMORY;"));
	// WAL is faster in most scenarios according to documentation
	DB.Execute(TEXT("PRAGMA journal_mode=WAL;"));
}

void FSubcommand_AssetRegistry::EnsureSchema(FSQLiteDatabase& DB)
{
	// "Id INTEGER PRIMARY KEY" is needed as an alias for rowid to allow foreign key constraints.
	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS AssetClasses (")
			TEXT("Id INTEGER PRIMARY KEY, ")
			TEXT("PackageName TEXT COLLATE NOCASE, ")
			TEXT("ClassName TEXT COLLATE NOCASE, ")
			TEXT("UNIQUE (PackageName, ClassName)")
		TEXT(");")
	);

	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS Packages (")
			TEXT("Id INTEGER PRIMARY KEY, ")
			TEXT("PackageName TEXT COLLATE NOCASE, ")
			TEXT("UNIQUE (PackageName)")
		TEXT(");")
	);

	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS PackageDependencies_Game (")
			TEXT("FromPackageId INTEGER, ")
			TEXT("ToPackageId INTEGER, ")
			TEXT("UNIQUE (FromPackageId, ToPackageId), ")
			TEXT("FOREIGN KEY (FromPackageId) REFERENCES Packages(Id), ")
			TEXT("FOREIGN KEY (ToPackageId) REFERENCES Packages(Id)")
		TEXT(");")
	);
	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS PackageDependencies_Build (")
			TEXT("FromPackageId INTEGER, ")
			TEXT("ToPackageId INTEGER, ")
			TEXT("UNIQUE (FromPackageId, ToPackageId), ")
			TEXT("FOREIGN KEY (FromPackageId) REFERENCES Packages(Id), ")
			TEXT("FOREIGN KEY (ToPackageId) REFERENCES Packages(Id)")
		TEXT(");")
	);
	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS PackageDependencies_Hard (")
			TEXT("FromPackageId INTEGER, ")
			TEXT("ToPackageId INTEGER, ")
			TEXT("UNIQUE (FromPackageId, ToPackageId), ")
			TEXT("FOREIGN KEY (FromPackageId) REFERENCES Packages(Id), ")
			TEXT("FOREIGN KEY (ToPackageId) REFERENCES Packages(Id)")
		TEXT(");")
	);

	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS Assets (")
			TEXT("Id INTEGER PRIMARY KEY, ")
			TEXT("PackageId INTEGER, ")
			TEXT("AssetName TEXT COLLATE NOCASE, ")
			TEXT("AssetClassId INTEGER, ")
			TEXT("OptionalOuterPath TEXT COLLATE NOCASE, ")
			TEXT("PackageFlags INTEGER, ") // TODO: Move to a separate table?
			TEXT("UNIQUE (PackageId, AssetName), ")
			TEXT("FOREIGN KEY (PackageId) REFERENCES Packages(Id), ")
			TEXT("FOREIGN KEY (AssetClassId) REFERENCES AssetClasses(Id)")
		TEXT(");")
	);

	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS Tags (")
			TEXT("Id INTEGER PRIMARY KEY, ")
			TEXT("TagName TEXT COLLATE NOCASE, ")
			TEXT("UNIQUE (TagName)")
		TEXT(");")
	);

	DB.Execute(
		TEXT("CREATE TABLE IF NOT EXISTS AssetTags (")
			TEXT("AssetId INTEGER, ")
			TEXT("TagId INTEGER, ")
			TEXT("TagValue TEXT COLLATE NOCASE, ")
			TEXT("UNIQUE (AssetId, TagId), ")
			TEXT("FOREIGN KEY (AssetId) REFERENCES Assets(Id), ")
			TEXT("FOREIGN KEY (TagId) REFERENCES Tags(Id)")
		TEXT(");")
	);
}

FResult FSubcommand_AssetRegistry::ImportAssetRegistryBin(FSQLiteDatabase& DB, const FString& BinInputPath)
{
	double StartTime = FPlatformTime::Seconds();
	UE_LOGFMT(LogUnrealPackageTool, Display, "Trying to load asset registry state from {Path}", BinInputPath);
	TResult<FAssetRegistryState> StateResult = LoadAssetRegistryState(*BinInputPath);
	if (StateResult.HasError())
	{
		return MakeError(StateResult.StealError());
	}
	FAssetRegistryState State = StateResult.StealValue();
	UE_LOGFMT(LogUnrealPackageTool, Display, "Loaded in {Duration}s", FPlatformTime::Seconds() - StartTime);
	StartTime = FPlatformTime::Seconds();

	DB.Execute(TEXT("BEGIN IMMEDIATE TRANSACTION;"));
	bool bCommitted = false;

	ON_SCOPE_EXIT
	{
		if (!bCommitted)
		{
			DB.Execute(TEXT("ROLLBACK;"));
		}
	};

	// Prepare every statement up front. They stay live for the whole import, so each needs its own
	// variable; a prepare failure (malformed SQL) aborts the import. ON CONFLICT DO UPDATE SET
	// X=Excluded.X is a no-op write whose only purpose is to make RETURNING fire on the conflict branch.
	// Plain INSERT OR IGNORE ... RETURNING doesn't return the existing rowid, which would force a
	// follow-up SELECT.
	TResult<FSQLitePreparedStatement> InsertPackageResult = PrepareStatement(DB,
		TEXT("INSERT INTO Packages (PackageName) VALUES (?1) ")
		TEXT("ON CONFLICT DO UPDATE SET PackageName=Excluded.PackageName RETURNING ROWID;"));
	if (InsertPackageResult.HasError())
	{
		return MakeError(InsertPackageResult.StealError());
	}
	FSQLitePreparedStatement InsertPackage = InsertPackageResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertClassResult = PrepareStatement(DB,
		TEXT("INSERT INTO AssetClasses (PackageName, ClassName) VALUES (?1, ?2) ")
		TEXT("ON CONFLICT DO UPDATE SET PackageName=Excluded.PackageName RETURNING ROWID;"));
	if (InsertClassResult.HasError())
	{
		return MakeError(InsertClassResult.StealError());
	}
	FSQLitePreparedStatement InsertClass = InsertClassResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertTagResult = PrepareStatement(DB,
		TEXT("INSERT INTO Tags (TagName) VALUES (?1) ")
		TEXT("ON CONFLICT DO UPDATE SET TagName=Excluded.TagName RETURNING ROWID;"));
	if (InsertTagResult.HasError())
	{
		return MakeError(InsertTagResult.StealError());
	}
	FSQLitePreparedStatement InsertTag = InsertTagResult.StealValue();

	// Asset upsert: the new bin is authoritative for any (package, name) it touches, so the
	// non-key columns get overwritten on conflict.
	TResult<FSQLitePreparedStatement> InsertAssetResult = PrepareStatement(DB,
		TEXT("INSERT INTO Assets (PackageId, AssetName, AssetClassId, OptionalOuterPath, PackageFlags) ")
		TEXT("VALUES (?1, ?2, ?3, ?4, ?5) ")
		TEXT("ON CONFLICT (PackageId, AssetName) DO UPDATE SET ")
			TEXT("AssetClassId=Excluded.AssetClassId, ")
			TEXT("OptionalOuterPath=Excluded.OptionalOuterPath, ")
			TEXT("PackageFlags=Excluded.PackageFlags ")
		TEXT("RETURNING ROWID;"));
	if (InsertAssetResult.HasError())
	{
		return MakeError(InsertAssetResult.StealError());
	}
	FSQLitePreparedStatement InsertAsset = InsertAssetResult.StealValue();

	TResult<FSQLitePreparedStatement> DeleteAssetTagsResult = PrepareStatement(DB,
		TEXT("DELETE FROM AssetTags WHERE AssetId=?1;"));
	if (DeleteAssetTagsResult.HasError())
	{
		return MakeError(DeleteAssetTagsResult.StealError());
	}
	FSQLitePreparedStatement DeleteAssetTags = DeleteAssetTagsResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertAssetTagResult = PrepareStatement(DB,
		TEXT("INSERT INTO AssetTags (AssetId, TagId, TagValue) VALUES (?1, ?2, ?3);"));
	if (InsertAssetTagResult.HasError())
	{
		return MakeError(InsertAssetTagResult.StealError());
	}
	FSQLitePreparedStatement InsertAssetTag = InsertAssetTagResult.StealValue();

	TResult<FSQLitePreparedStatement> DeleteGameDependenciesResult = PrepareStatement(DB,
		TEXT("DELETE FROM PackageDependencies_Game WHERE FromPackageId=?1; "));
	if (DeleteGameDependenciesResult.HasError())
	{
		return MakeError(DeleteGameDependenciesResult.StealError());
	}
	FSQLitePreparedStatement DeleteGameDependencies = DeleteGameDependenciesResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertGameDependencyResult = PrepareStatement(DB,
		TEXT("INSERT INTO PackageDependencies_Game (FromPackageId, ToPackageId) VALUES (?1, ?2) ")
		TEXT("ON CONFLICT DO NOTHING;"));
	if (InsertGameDependencyResult.HasError())
	{
		return MakeError(InsertGameDependencyResult.StealError());
	}
	FSQLitePreparedStatement InsertGameDependency = InsertGameDependencyResult.StealValue();

	TResult<FSQLitePreparedStatement> DeleteBuildDependenciesResult = PrepareStatement(DB,
		TEXT("DELETE FROM PackageDependencies_Build WHERE FromPackageId=?1; "));
	if (DeleteBuildDependenciesResult.HasError())
	{
		return MakeError(DeleteBuildDependenciesResult.StealError());
	}
	FSQLitePreparedStatement DeleteBuildDependencies = DeleteBuildDependenciesResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertBuildDependencyResult = PrepareStatement(DB,
		TEXT("INSERT INTO PackageDependencies_Build (FromPackageId, ToPackageId) VALUES (?1, ?2) ")
		TEXT("ON CONFLICT DO NOTHING;"));
	if (InsertBuildDependencyResult.HasError())
	{
		return MakeError(InsertBuildDependencyResult.StealError());
	}
	FSQLitePreparedStatement InsertBuildDependency = InsertBuildDependencyResult.StealValue();

	TResult<FSQLitePreparedStatement> DeleteHardDependenciesResult = PrepareStatement(DB,
		TEXT("DELETE FROM PackageDependencies_Hard WHERE FromPackageId=?1; "));
	if (DeleteHardDependenciesResult.HasError())
	{
		return MakeError(DeleteHardDependenciesResult.StealError());
	}
	FSQLitePreparedStatement DeleteHardDependencies = DeleteHardDependenciesResult.StealValue();

	TResult<FSQLitePreparedStatement> InsertHardDependencyResult = PrepareStatement(DB,
		TEXT("INSERT INTO PackageDependencies_Hard (FromPackageId, ToPackageId) VALUES (?1, ?2) ")
		TEXT("ON CONFLICT DO NOTHING;"));
	if (InsertHardDependencyResult.HasError())
	{
		return MakeError(InsertHardDependencyResult.StealError());
	}
	FSQLitePreparedStatement InsertHardDependency = InsertHardDependencyResult.StealValue();

	// TODO: FPackageData, keeping package id stable and/or removing other tables that use it
	TMap<FName, int64> PackageRowIds;
	TMap<FTopLevelAssetPath, int64> AssetClassRowIds;
	TMap<FName, int64> TagRowIds;

	auto GetPackageRowId = [&](FName PackageName) -> TResult<int64>
	{
		if (const int64* Existing = PackageRowIds.Find(PackageName))
		{
			return MakeValue(*Existing);
		}
		TResult<int64> RowId = Execute1<int64>(DB, InsertPackage, PackageName);
		if (RowId.HasError())
		{
			return MakeError(RowId.StealError());
		}
		int64 NewRowId = RowId.StealValue();
		PackageRowIds.Add(PackageName, NewRowId);
		return MakeValue(NewRowId);
	};
	auto GetAssetClassRowId = [&](const FTopLevelAssetPath& ClassPath) -> TResult<int64>
	{
		if (const int64* Existing = AssetClassRowIds.Find(ClassPath))
		{
			return MakeValue(*Existing);
		}
		TResult<int64> RowId = Execute1<int64>(DB, InsertClass, ClassPath.GetPackageName(), ClassPath.GetAssetName());
		if (RowId.HasError())
		{
			return MakeError(RowId.StealError());
		}
		int64 NewRowId = RowId.StealValue();
		AssetClassRowIds.Add(ClassPath, NewRowId);
		return MakeValue(NewRowId);
	};
	auto GetTagRowId = [&](FName TagName) -> TResult<int64>
	{
		if (const int64* Existing = TagRowIds.Find(TagName))
		{
			return MakeValue(*Existing);
		}
		TResult<int64> RowId = Execute1<int64>(DB, InsertTag, TagName);
		if (RowId.HasError())
		{
			return MakeError(RowId.StealError());
		}
		int64 NewRowId = RowId.StealValue();
		TagRowIds.Add(TagName, NewRowId);
		return MakeValue(NewRowId);
	};

	int32 NumAssets = 0;
	int32 NumTagValues = 0;

	// The enumeration callback returns bool, so it can't return an FError directly. A failed statement is
	// stashed in LoopError and stops the enumeration (return false); the error is propagated after the loop.
	TOptional<FError> LoopError;
	State.EnumerateAllAssets([&](const FAssetData& AssetData)
	{
		TResult<int64> PackageRowId = GetPackageRowId(AssetData.PackageName);
		if (PackageRowId.HasError())
		{
			LoopError.Emplace(PackageRowId.StealError());
			return false;
		}
		TResult<int64> AssetClassRowId = GetAssetClassRowId(AssetData.AssetClassPath);
		if (AssetClassRowId.HasError())
		{
			LoopError.Emplace(AssetClassRowId.StealError());
			return false;
		}

		TResult<int64> AssetRowId = Execute1<int64>(DB, InsertAsset,
			PackageRowId.GetValue(),
			AssetData.AssetName,
			AssetClassRowId.GetValue(),
			AssetData.GetOptionalOuterPathName(),
			AssetData.PackageFlags);
		if (AssetRowId.HasError())
		{
			LoopError.Emplace(AssetRowId.StealError());
			return false;
		}
		const int64 AssetId = AssetRowId.GetValue();

		// The new bin owns its assets' tag sets; wipe any prior tag rows before inserting fresh ones. The
		// same goes for dependencies, but only deleting the FROM dependencies for this asset - may leave us
		// out of sync but not handling that for now.
		for (FSQLitePreparedStatement* Delete : { &DeleteAssetTags, &DeleteGameDependencies, &DeleteBuildDependencies, &DeleteHardDependencies })
		{
			if (FResult Result = Execute0(DB, *Delete, AssetId); Result.HasError())
			{
				LoopError.Emplace(Result.StealError());
				return false;
			}
		}
		for (const TPair<FName, FAssetTagValueRef>& Tag : AssetData.TagsAndValues)
		{
			TResult<int64> TagRowId = GetTagRowId(Tag.Key);
			if (TagRowId.HasError())
			{
				LoopError.Emplace(TagRowId.StealError());
				return false;
			}
			if (FResult Result = Execute0(DB, InsertAssetTag, AssetId, TagRowId.GetValue(), Tag.Value.AsString()); Result.HasError())
			{
				LoopError.Emplace(Result.StealError());
				return false;
			}
			++NumTagValues;
		}
		++NumAssets;
		return true;
	});
	if (LoopError.IsSet())
	{
		return MakeError(MoveTemp(*LoopError));
	}
	UE_LOGFMT(LogUnrealPackageTool, Display,
		"Imported {AssetCount} assets, {TagValueCount} tag values, {ClassCount} classes, {TagNameCount} tag names, {PackageCount} packages in {Duration}s",
		NumAssets, NumTagValues, AssetClassRowIds.Num(), TagRowIds.Num(), PackageRowIds.Num(),
		FPlatformTime::Seconds() - StartTime);
	StartTime = FPlatformTime::Seconds();

	// Handle dependencies separately after all packages are added so we don't need to upsert packages during the loop
	int32 NumDependencyEdges = 0;
	TArray<FAssetDependency> OutDependencies;
	for (const TPair<FName, int64>& Pair : PackageRowIds)
	{
		OutDependencies.Reset();
		State.GetDependencies(FAssetIdentifier(Pair.Key), OutDependencies, UE::AssetRegistry::EDependencyCategory::Package);
		for (const FAssetDependency& Dependency : OutDependencies)
		{
			const int64* DependencyRowId = PackageRowIds.Find(Dependency.AssetId.PackageName);
			if (!DependencyRowId)
			{
				// This should only be the case for packages which are never part of the asset registry, such as /Script/ModuleName or /Engine/Transient.
				// We do not expect to drop real package dependencies here because every .bin should be internally consistent, 
				// i.e. covering an overlapping set of assets but including all necessary info for those objects
				// So EnumerateAllAssets above should have inserted all package that matter. 
				// If this changes, the fix would be to enforce an import ordering for "dependent" asset registry shards, i.e. match runtime chunk dependency order.
				continue;
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Game))
			{
				if (FResult Result = Execute0(DB, InsertGameDependency, Pair.Value, *DependencyRowId); Result.HasError())
				{
					return MakeError(Result.StealError());
				}
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Build))
			{
				if (FResult Result = Execute0(DB, InsertBuildDependency, Pair.Value, *DependencyRowId); Result.HasError())
				{
					return MakeError(Result.StealError());
				}
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Hard))
			{
				if (FResult Result = Execute0(DB, InsertHardDependency, Pair.Value, *DependencyRowId); Result.HasError())
				{
					return MakeError(Result.StealError());
				}
			}
			++NumDependencyEdges;
		}
	}
	UE_LOGFMT(LogUnrealPackageTool, Display, "Imported {Count} package dependency edges in {Duration}s", NumDependencyEdges, FPlatformTime::Seconds() - StartTime);

	// TODO: Non-package (searchable name) dependencies
	// TODO: Other types of dependency, can we query which asset identifiers exist without knowing?

	if (!DB.Execute(TEXT("END TRANSACTION;")))
	{
		return MakeError(Errors::FailedToExecuteStatement(DB.GetLastError()));
	}
	bCommitted = true;

	return MakeValue();
}

namespace
{
	// CSV emission helpers -- RFC 4180-style quoting compatible with PostgreSQL COPY (FORMAT csv).

	// Append one CSV field to Out. The field is wrapped in double-quotes only when it contains a comma,
	// double-quote, CR or LF (matching csv.writer's QUOTE_MINIMAL and what COPY csv accepts); an
	// embedded double-quote is doubled. The caller writes the comma that separates fields.
	void AppendCsvField(FStringBuilderBase& Out, FStringView Value)
	{
		bool bNeedsQuoting = false;
		for (TCHAR C : Value)
		{
			if (C == TEXT(',') || C == TEXT('"') || C == TEXT('\n') || C == TEXT('\r'))
			{
				bNeedsQuoting = true;
				break;
			}
		}
		if (!bNeedsQuoting)
		{
			Out << Value;
			return;
		}
		Out.AppendChar(TEXT('"'));
		for (TCHAR C : Value)
		{
			if (C == TEXT('"'))
			{
				Out.AppendChar(TEXT('"'));
			}
			Out.AppendChar(C);
		}
		Out.AppendChar(TEXT('"'));
	}

	// Append an asset's tag keys as a Postgres array external text literal, e.g. {"TagA","TagB"} (or {}
	// when there are none). Each element is double-quoted with " and \ backslash-escaped inside it,
	// which is valid for any content. The result is the raw array value; the caller passes it through
	// AppendCsvField so COPY parses it into the TEXT[] column.
	void AppendTagsArrayLiteral(FStringBuilderBase& Out, const FAssetData& AssetData)
	{
		Out.AppendChar(TEXT('{'));
		bool bFirst = true;
		TStringBuilder<128> Key;
		for (const TPair<FName, FAssetTagValueRef>& Tag : AssetData.TagsAndValues)
		{
			if (!bFirst)
			{
				Out.AppendChar(TEXT(','));
			}
			bFirst = false;
			Key.Reset();
			Tag.Key.AppendString(Key);
			Out.AppendChar(TEXT('"'));
			for (TCHAR C : Key.ToView())
			{
				if (C == TEXT('\\') || C == TEXT('"'))
				{
					Out.AppendChar(TEXT('\\'));
				}
				Out.AppendChar(C);
			}
			Out.AppendChar(TEXT('"'));
		}
		Out.AppendChar(TEXT('}'));
	}
}

FResult FSubcommand_AssetRegistry::Main_Export()
{
	const bool bStreamingToStdout = (OutputType == EOutputType::Stdout);
	if (!bStreamingToStdout)
	{
		// Data goes to files, so stdout is free for progress logs.
		FSelfRegisteringExec::StaticExec(nullptr, TEXT("log reset"), *GLog);
	}
	// In stdout mode the export stream owns stdout; engine/log output stays off it
	// (bAllowEngineStdioOutput=false in UnrealPackageTool.Target.cs keeps engine writes off stdout).
	// Progress timings still reach the log file, so nothing is lost.

	const bool bCsv = (ExportOptions.Format == FExportOptions::EFormat::Csv);

	// Which datasets to emit. Directory mode writes all three; single-table mode emits exactly one.
	const bool bEmitAssets   = !ExportOptions.bSingleTable || ExportOptions.Table == FExportOptions::ETable::Assets;
	const bool bEmitPackages = !ExportOptions.bSingleTable || ExportOptions.Table == FExportOptions::ETable::Packages;
	const bool bEmitDeps     = !ExportOptions.bSingleTable || ExportOptions.Table == FExportOptions::ETable::PackageDeps;
	// The package-name set dedupes the packages records and filters dependency targets; it is only
	// needed when emitting packages or dependencies.
	const bool bNeedPackageSet = bEmitPackages || bEmitDeps;

	double StartTime = FPlatformTime::Seconds();
	const FString& BinInputPath = BinInput[0];
	UE_LOGFMT(LogUnrealPackageTool, Display, "Trying to load asset registry state from {Path}", BinInputPath);
	TResult<FAssetRegistryState> StateResult = LoadAssetRegistryState(*BinInputPath);
	if (StateResult.HasError())
	{
		return MakeError(StateResult.StealError());
	}
	FAssetRegistryState State = StateResult.StealValue();
	UE_LOGFMT(LogUnrealPackageTool, Display, "Loaded in {Duration}s", FPlatformTime::Seconds() - StartTime);
	StartTime = FPlatformTime::Seconds();

	// One file per emitted table; mirrors the SQLite schema's Assets / Packages / PackageDependencies_*
	// split. In single-table file/stdout mode exactly one of these is created, so CreateOutput resolves
	// to the single requested destination.
	const TCHAR* Ext = bCsv ? TEXT(".csv") : TEXT(".ndjson");
	auto MakeOut = [&](FStringView Base) -> TResult<FOutput>
	{
		TStringBuilder<64> Name;
		Name << Base << Ext;
		return CreateOutput(Name.ToView());
	};
	FOutput AssetsOut;
	FOutput PackagesOut;
	FOutput DepsOut;
	if (bEmitAssets)
	{
		TResult<FOutput> Out = MakeOut(TEXTVIEW("assets"));
		if (Out.HasError())
		{
			return MakeError(Out.StealError());
		}
		AssetsOut = Out.StealValue();
	}
	if (bEmitPackages)
	{
		TResult<FOutput> Out = MakeOut(TEXTVIEW("packages"));
		if (Out.HasError())
		{
			return MakeError(Out.StealError());
		}
		PackagesOut = Out.StealValue();
	}
	if (bEmitDeps)
	{
		TResult<FOutput> Out = MakeOut(TEXTVIEW("package_deps"));
		if (Out.HasError())
		{
			return MakeError(Out.StealError());
		}
		DepsOut = Out.StealValue();
	}

	// Append one already-built line (no trailing newline) plus a '\n' to an archive.
	auto WriteLine = [](FOutput& Out, FStringView LineBuffer)
	{
		WriteString(LineBuffer, *Out.Archive);
		const UTF8CHAR Newline = (UTF8CHAR)'\n';
		Out.Archive->Serialize((void*)&Newline, sizeof(Newline));
	};

	using FCondensedWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	using FCondensedWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	// Pass 1: one record per asset; collect the set of packages and emit a packages record the first
	// time each is seen. Mirrors the EnumerateAllAssets pass in ImportAssetRegistryBin.
	TSet<FName> PackageNames;
	FString Line;              // reused NDJSON line / scratch JSON buffer (tag_values in CSV mode)
	TStringBuilder<1024> Row;  // reused CSV row buffer
	int32 NumAssets = 0;
	int32 NumTagValues = 0;
	State.EnumerateAllAssets([&](const FAssetData& AssetData)
	{
		if (bEmitAssets)
		{
			if (bCsv)
			{
				// Columns: soft_path, package, class, package_flags, outer_path, tags, tag_values
				Row.Reset();
				AppendCsvField(Row, AssetData.GetSoftObjectPath().ToString());
				Row.AppendChar(TEXT(','));
				AppendCsvField(Row, AssetData.PackageName.ToString());
				Row.AppendChar(TEXT(','));
				AppendCsvField(Row, AssetData.AssetClassPath.ToString());
				Row.AppendChar(TEXT(','));
				Row.Appendf(TEXT("%u"), AssetData.PackageFlags);
				Row.AppendChar(TEXT(','));
				if (const FName OuterPath = AssetData.GetOptionalOuterPathName(); !OuterPath.IsNone())
				{
					AppendCsvField(Row, OuterPath.ToString());
				}
				Row.AppendChar(TEXT(','));
				{
					TStringBuilder<512> TagsLiteral;
					AppendTagsArrayLiteral(TagsLiteral, AssetData);
					AppendCsvField(Row, TagsLiteral.ToView());
				}
				Row.AppendChar(TEXT(','));
				{
					// tag_values as a compact JSON object, then CSV-escaped, so COPY parses it into JSONB.
					Line.Reset();
					TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Line);
					Writer->WriteObjectStart();
					for (const TPair<FName, FAssetTagValueRef>& Tag : AssetData.TagsAndValues)
					{
						Writer->WriteValue(Tag.Key.ToString(), Tag.Value.AsString());
						++NumTagValues;
					}
					Writer->WriteObjectEnd();
					Writer->Close();
					AppendCsvField(Row, Line);
				}
				WriteLine(AssetsOut, Row.ToView());
			}
			else
			{
				Line.Reset();
				{
					TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Line);
					Writer->WriteObjectStart();
					Writer->WriteValue(TEXT("_id"), AssetData.GetSoftObjectPath().ToString());
					Writer->WriteValue(TEXT("package"), AssetData.PackageName.ToString());
					Writer->WriteValue(TEXT("class"), AssetData.AssetClassPath.ToString());
					Writer->WriteValue(TEXT("packageFlags"), static_cast<int64>(AssetData.PackageFlags));

					const FName OuterPath = AssetData.GetOptionalOuterPathName();
					if (!OuterPath.IsNone())
					{
						Writer->WriteValue(TEXT("outer"), OuterPath.ToString());
					}

					Writer->WriteArrayStart(TEXT("tags"));
					for (const TPair<FName, FAssetTagValueRef>& Tag : AssetData.TagsAndValues)
					{
						Writer->WriteValue(Tag.Key.ToString());
					}
					Writer->WriteArrayEnd();

					Writer->WriteObjectStart(TEXT("tagValues"));
					for (const TPair<FName, FAssetTagValueRef>& Tag : AssetData.TagsAndValues)
					{
						Writer->WriteValue(Tag.Key.ToString(), Tag.Value.AsString());
						++NumTagValues;
					}
					Writer->WriteObjectEnd();

					Writer->WriteObjectEnd();
					Writer->Close();
				}
				WriteLine(AssetsOut, Line);
			}
		}

		if (bNeedPackageSet)
		{
			bool bAlreadyInSet = false;
			PackageNames.Add(AssetData.PackageName, &bAlreadyInSet);
			if (!bAlreadyInSet && bEmitPackages)
			{
				if (bCsv)
				{
					// Single column: name
					Row.Reset();
					AppendCsvField(Row, AssetData.PackageName.ToString());
					WriteLine(PackagesOut, Row.ToView());
				}
				else
				{
					Line.Reset();
					{
						TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Line);
						Writer->WriteObjectStart();
						Writer->WriteValue(TEXT("name"), AssetData.PackageName.ToString());
						Writer->WriteObjectEnd();
						Writer->Close();
					}
					WriteLine(PackagesOut, Line);
				}
			}
		}

		++NumAssets;
		return true;
	});
	UE_LOGFMT(LogUnrealPackageTool, Display,
		"Exported {AssetCount} assets, {TagValueCount} tag values, {PackageCount} packages in {Duration}s",
		NumAssets, NumTagValues, PackageNames.Num(), FPlatformTime::Seconds() - StartTime);
	StartTime = FPlatformTime::Seconds();

	if (!bEmitDeps)
	{
		return MakeValue();
	}

	// Pass 2: dependency edges. Mirrors the second pass in ImportAssetRegistryBin: route each edge into
	// the Game/Build/Hard kinds it belongs to (an edge in multiple categories emits multiple records),
	// and skip targets that are not packages with assets of their own (e.g. /Script/... or /Engine/Transient).
	int32 NumDependencyEdges = 0;
	TArray<FAssetDependency> OutDependencies;
	auto EmitEdge = [&](FName From, FName To, const TCHAR* Kind)
	{
		if (bCsv)
		{
			// Columns: from_pkg, to_pkg, kind
			Row.Reset();
			AppendCsvField(Row, From.ToString());
			Row.AppendChar(TEXT(','));
			AppendCsvField(Row, To.ToString());
			Row.AppendChar(TEXT(','));
			AppendCsvField(Row, FStringView(Kind));
			WriteLine(DepsOut, Row.ToView());
		}
		else
		{
			Line.Reset();
			{
				TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Line);
				Writer->WriteObjectStart();
				Writer->WriteValue(TEXT("from"), From.ToString());
				Writer->WriteValue(TEXT("to"), To.ToString());
				Writer->WriteValue(TEXT("kind"), Kind);
				Writer->WriteObjectEnd();
				Writer->Close();
			}
			WriteLine(DepsOut, Line);
		}
		++NumDependencyEdges;
	};
	for (const FName PackageName : PackageNames)
	{
		OutDependencies.Reset();
		State.GetDependencies(FAssetIdentifier(PackageName), OutDependencies, UE::AssetRegistry::EDependencyCategory::Package);
		for (const FAssetDependency& Dependency : OutDependencies)
		{
			const FName TargetPackage = Dependency.AssetId.PackageName;
			if (!PackageNames.Contains(TargetPackage))
			{
				// Same filtering as the SQLite path: drop dependency targets that never appear as packages
				// with their own assets (e.g. /Script/ModuleName, /Engine/Transient).
				continue;
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Game))
			{
				EmitEdge(PackageName, TargetPackage, TEXT("Game"));
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Build))
			{
				EmitEdge(PackageName, TargetPackage, TEXT("Build"));
			}
			if (EnumHasAllFlags(Dependency.Properties, UE::AssetRegistry::EDependencyProperty::Hard))
			{
				EmitEdge(PackageName, TargetPackage, TEXT("Hard"));
			}
		}
	}
	UE_LOGFMT(LogUnrealPackageTool, Display, "Exported {Count} package dependency edges in {Duration}s",
		NumDependencyEdges, FPlatformTime::Seconds() - StartTime);

	return MakeValue();
}

FResult FSubcommand_AssetRegistry::Main_Print()
{
	TResult<FAssetRegistryState> StateResult = LoadAssetRegistryState(BinInput.Num() ? *BinInput[0] : nullptr);
	if (StateResult.HasError())
	{
		return MakeError(StateResult.StealError());
	}
	FAssetRegistryState State = StateResult.StealValue();

	TResult<FOutput> OutputFile = CreateOutput(TEXTVIEW("AssetRegistryData.txt"));
	if (OutputFile.HasError())
	{
		return MakeError(OutputFile.StealError());
	}
	FStructuredOutput Output{ OutputFile.StealValue() };
	FStructuredArchive::FRecord Root = Output->Open().EnterRecord();
	if (PrintOptions.bAssetNames)
	{
		FStructuredArchive::FStream Array = Root.EnterField(TEXT("AssetNames")).EnterStream();
		State.EnumerateAllAssets([&](const FAssetData& AssetData) 
		{
			FSoftObjectPath Path = AssetData.GetSoftObjectPath();
			Array << Path;
			return true;
		});
	}
	if (PrintOptions.bTags)
	{
		FStructuredArchive::FStream Array = Root.EnterField(TEXT("Tags")).EnterStream();
		State.EnumerateTags([&](FName TagName)
		{
			Array << TagName;
			return true;
		});
	}

	return MakeValue();
}

#if ASSET_REGISTRY_STATE_DUMPING_ENABLED
FResult FSubcommand_AssetRegistry::Main_Dump()
{
	TResult<FAssetRegistryState> StateResult = LoadAssetRegistryState(BinInput.Num() ? *BinInput[0] : nullptr);
	if (StateResult.HasError())
	{
		return MakeError(StateResult.StealError());
	}
	FAssetRegistryState State = StateResult.StealValue();

	TArray<FString> Pages;
	
	// TODO: Move args directly to option parsing
	TArray<FString> Args;
	if (DumpOptions.bAll)
	{
		Args.Emplace(TEXT("All"));
	}

	if (DumpOptions.bByObjectPath)
	{
		Args.Emplace(TEXT("ObjectPath"));
	}

	if (DumpOptions.bByPackageName)
	{
		Args.Emplace(TEXT("PackageName"));
	}

	if (DumpOptions.bByPath)
	{
		Args.Emplace(TEXT("Path"));
	}

	if (DumpOptions.bByClass)
	{
		Args.Emplace(TEXT("Class"));
	}

	if (DumpOptions.bByTag)
	{
		Args.Emplace(TEXT("Tag"));
	}

	if (DumpOptions.bAssetTags)
	{
		Args.Emplace(TEXT("AssetTags"));
	}

	if (DumpOptions.bDependencies)
	{
		Args.Emplace(TEXT("Dependencies"));
	}

	if (DumpOptions.bDependencyDetails)
	{
		Args.Emplace(TEXT("DependencyDetails"));
	}

	if (DumpOptions.bLegacyDependencies)
	{
		Args.Emplace(TEXT("LegacyDependencies"));
	}

	if (DumpOptions.bPackageData)
	{
		Args.Emplace(TEXT("PackageData"));
	}

	if (DumpOptions.bAssetBundles)
	{
		Args.Emplace(TEXT("AssetBundles"));
	}

	State.Dump(Args, Pages, 10000);
	for (int32 i=0; i < Pages.Num(); ++i)
	{
		TResult<FOutput> Output = CreateOutput(WriteToString<256>(TEXT("AssetRegistryDump_"), i, TEXT(".txt")));
		if (Output.HasError())
		{
			return MakeError(Output.StealError());
		}
		FOutput OutputFile = Output.StealValue();
		WriteString(Pages[i], *OutputFile.Archive);
	}

	return MakeValue();
}
#endif // ASSET_REGISTRY_STATE_DUMPING_ENABLED

FSubcommand_AssetRegistry GSubcommand_AssetRegistry;

}