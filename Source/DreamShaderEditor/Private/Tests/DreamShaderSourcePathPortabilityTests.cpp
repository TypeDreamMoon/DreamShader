// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
//
// Generated assets are committed, often into another repository than the one that holds their sources, so nothing
// DreamShader writes into one may name the machine that built it. The stamps spell a source relative to the project
// directory, or to a DreamShader root for a source outside the project, or by its file name alone; a ThinCustom
// instance used to keep its own copy of the absolute path in SourceFilePath, and that copy went into every saved
// instance. These tests build a ThinCustom material and read everything the package holds, and check that an
// instance an older DreamShader wrote is rebuilt once and leaves the absolute path behind.

#include "Tests/DreamShaderTestCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DreamShaderGeneratedAssets.h"
#include "DreamShaderMaterialInstance.h"
#include "DreamShaderModule.h"
#include "DreamShaderVersionCompat.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Regex.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::DreamShader::Editor::Private::Tests
{
	// Fixture helpers shared with DreamShaderAutomationTests.cpp (defined there, external linkage).
	void AddExpectedNewAssetProbeWarnings(FAutomationTestBase& Test, const FString& ObjectPath);
	void AddExpectedAutomationCleanupWarnings(FAutomationTestBase& Test);
}

// This file's own namespace: the module builds as a unity blob.
namespace UE::DreamShader::Editor::Private::SourcePathPortabilityTests
{
	FString WithoutTrailingSlash(FString Path)
	{
		FPaths::NormalizeDirectoryName(Path);
		return Path;
	}

	/** The directories that must never appear in a generated asset, absolute, in both slash spellings. */
	TArray<FString> MachineDirectories()
	{
		TArray<FString> Directories;
		for (const FString& Directory : {
			FPaths::ProjectDir(), FPaths::EngineDir(), FPaths::RootDir(),
			FString(FPlatformProcess::UserHomeDir()), FString(FPlatformProcess::UserDir()), FString(FPlatformProcess::UserTempDir()) })
		{
			const FString Full = WithoutTrailingSlash(FPaths::ConvertRelativePathToFull(Directory));
			// A bare drive ("C:") would match every drive-letter path, which the pattern check covers.
			if (Full.Len() <= 3)
			{
				continue;
			}
			Directories.AddUnique(Full);
			Directories.AddUnique(Full.Replace(TEXT("/"), TEXT("\\")));
		}
		return Directories;
	}

	/** Why a string names this machine, or empty. */
	FString FindMachinePath(const FString& Value, const TArray<FString>& Directories)
	{
		// "C:/", "d:\" anywhere in the value, not only at its start: DreamShader.SourceSpans is JSON.
		const FRegexPattern DrivePattern(TEXT("(^|[^A-Za-z0-9])[A-Za-z]:[\\\\/]"));
		FRegexMatcher Matcher(DrivePattern, Value);
		if (Matcher.FindNext())
		{
			return TEXT("a drive-letter path");
		}
		for (const FString& Directory : Directories)
		{
			if (Value.Contains(Directory, ESearchCase::IgnoreCase))
			{
				return FString::Printf(TEXT("'%s'"), *Directory);
			}
		}
		return FString();
	}

	/** A saved package stores a string as ANSI when it can and as UTF-16 when it cannot; look for both. LoweredBytes is lower case. */
	bool FileContains(const TArray<uint8>& LoweredBytes, const FString& Needle)
	{
		const FString Lowered = Needle.ToLower();
		TArray<uint8> Ansi;
		TArray<uint8> Wide;
		for (const TCHAR Character : Lowered)
		{
			Ansi.Add(uint8(Character & 0xFF));
			Wide.Add(uint8(Character & 0xFF));
			Wide.Add(uint8((Character >> 8) & 0xFF));
		}
		const auto Contains = [&LoweredBytes](const TArray<uint8>& Pattern)
		{
			if (Pattern.IsEmpty() || Pattern.Num() > LoweredBytes.Num())
			{
				return false;
			}
			for (int32 Start = 0; Start + Pattern.Num() <= LoweredBytes.Num(); ++Start)
			{
				if (FMemory::Memcmp(LoweredBytes.GetData() + Start, Pattern.GetData(), Pattern.Num()) == 0)
				{
					return true;
				}
			}
			return false;
		};
		return Contains(Ansi) || Contains(Wide);
	}

	/** Every value in the package's metadata, not only the keys DreamShader knows it writes. Answers how many it read. */
	int32 CheckPackageMetadata(FAutomationTestBase& Test, const TCHAR* What, UPackage* Package, const TArray<FString>& Directories)
	{
		int32 Values = 0;
		const auto CheckValues = [&](const TMap<FName, FString>& Map)
		{
			for (const TPair<FName, FString>& Entry : Map)
			{
				++Values;
				const FString Why = FindMachinePath(Entry.Value, Directories);
				Test.TestTrue(FString::Printf(TEXT("%s: metadata %s holds no path of this machine (%s: %s)"),
					What, *Entry.Key.ToString(), *Why, *Entry.Value.Left(200)), Why.IsEmpty());
			}
		};
#if DREAMSHADER_UE_VERSION_AT_LEAST(5, 6)
		const FMetaData& MetaData = Package->GetMetaData();
		for (const auto& Object : MetaData.ObjectMetaDataMap)
		{
			CheckValues(Object.Value);
		}
		CheckValues(MetaData.RootMetaDataMap);
#else
		if (const UMetaData* MetaData = Package->GetMetaData())
		{
			for (const auto& Object : MetaData->ObjectMetaDataMap)
			{
				CheckValues(Object.Value);
			}
			CheckValues(MetaData->RootMetaDataMap);
		}
#endif
		return Values;
	}

	/** The saved file, whatever wrote into it. */
	void CheckSavedFile(FAutomationTestBase& Test, const TCHAR* What, UPackage* Package, const TArray<FString>& Needles)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
		TArray<uint8> Bytes;
		if (!Test.TestTrue(FString::Printf(TEXT("%s: the saved asset can be read"), What), FFileHelper::LoadFileToArray(Bytes, *Filename)))
		{
			return;
		}
		for (uint8& Byte : Bytes)
		{
			if (Byte >= 'A' && Byte <= 'Z')
			{
				Byte += 'a' - 'A';
			}
		}
		for (const FString& Needle : Needles)
		{
			Test.TestFalse(FString::Printf(TEXT("%s: the saved asset does not contain '%s'"), What, *Needle), FileContains(Bytes, Needle));
		}
	}

	FString MakeThinCustomSource(const FString& Name, const TCHAR* Red)
	{
		return FString::Printf(TEXT("#pragma material(Backend = ThinCustom, ShadingModel = Unlit)\n"
			"export void %s(inout material m) { m.EmissiveColor = float3(%s, 0, 0); }\n"), *Name, Red);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderSourcePathSpellingTest,
	"DreamShader.Compiler2.Provenance.SourcePathSpelling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The stamp's spelling, and that it resolves back, without building anything: a source inside the project, one in
// each DreamShader root, one outside both, and the absolute path an older stamp holds.
bool FDreamShaderSourcePathSpellingTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::SourcePathPortabilityTests;

	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString ProjectDir = WithoutTrailingSlash(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));

	// Inside the project: relative to it, exactly as every stamp before this was.
	const FString InProject = UE::DreamShader::NormalizeSourceFilePath(ProjectDir / TEXT("Saved/DreamShaderTests") / Id / TEXT("M_Portable.dss"));
	const FString InProjectStamp = MakeProjectRelativeSourcePath(InProject);
	TestEqual(TEXT("A source inside the project is stamped relative to it"), InProjectStamp, FString(TEXT("Saved/DreamShaderTests/")) + Id + TEXT("/M_Portable.dss"));
	TestTrue(TEXT("That stamp is portable"), IsPortableSourceStamp(InProjectStamp));
	TestEqual(TEXT("That stamp resolves to the source"), ResolveStampedSourcePath(InProjectStamp), InProject);
	TestEqual(TEXT("The Project pseudo-root names the same file"), ResolveStampedSourcePath(TEXT("Project:") + InProjectStamp), InProject);

	// Each DreamShader root by its token. Spelled for a root inside the project too, which no stamp writes.
	for (const UE::DreamShader::FDreamShaderSourceRoot& Root : UE::DreamShader::GetSourceShaderRoots())
	{
		const FString Token = Root.bIsProjectRoot ? FString(TEXT("Game")) : FString(TEXT("Plugin.")) + Root.PluginName;
		TestEqual(FString::Printf(TEXT("'%s:' resolves under that root"), *Token),
			ResolveStampedSourcePath(Token + TEXT(":Materials/M_Portable.dss")),
			UE::DreamShader::NormalizeSourceFilePath(Root.Directory / TEXT("Materials/M_Portable.dss")));
	}
	TestTrue(TEXT("A root this project does not have resolves to nothing"), ResolveStampedSourcePath(TEXT("Plugin.NoSuchPlugin_") + Id + TEXT(":M.dss")).IsEmpty());

	// Outside the project and every root: the file name alone. Under the user profile on purpose: the path most
	// likely to carry a user name.
	const FString Outside = UE::DreamShader::NormalizeSourceFilePath(FPaths::ConvertRelativePathToFull(
		FString(FPlatformProcess::UserTempDir()) / (TEXT("DreamShaderTests_") + Id) / TEXT("M_Portable.dss")));
	if (FPaths::IsUnderDirectory(Outside, ProjectDir) || UE::DreamShader::FindSourceRootForFile(Outside))
	{
		AddInfo(TEXT("The user temp directory is inside the project or a DreamShader root; the outside case is skipped."));
	}
	else
	{
		TestEqual(TEXT("A source outside the project and every root is stamped by its file name"), MakeProjectRelativeSourcePath(Outside), FString(TEXT("M_Portable.dss")));
	}

	// What an older DreamShader stamped: read, so the asset still finds its source, and never portable.
	TestFalse(TEXT("An absolute stamp is not portable"), IsPortableSourceStamp(InProject));
	TestEqual(TEXT("An absolute stamp still resolves to itself"), ResolveStampedSourcePath(InProject), InProject);
	TestFalse(TEXT("A drive letter is not read as a root token"), ResolveStampedSourcePath(TEXT("C:/M.dss")).IsEmpty());
	TestTrue(TEXT("An empty stamp resolves to nothing"), ResolveStampedSourcePath(FString()).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderNoMachinePathsTest,
	"DreamShader.Compiler2.Provenance.NoMachinePaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A ThinCustom material -- the instance and its hidden base in one package -- built and saved: no metadata value
// and no byte of the file names this machine. Then the same asset as an older DreamShader left it, with the
// absolute path in the instance: not current, rebuilt by the next plain compile, and current again afterwards.
bool FDreamShaderNoMachinePathsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;
	using namespace UE::DreamShader::Editor::Private::SourcePathPortabilityTests;

	const FString Name = TEXT("M_NoMachinePaths_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FDreamShaderCompile2Fixture Fixture(Name, TEXT("Portability"), TEXT("dss"));
	const FString ObjectPath = Fixture.MakeObjectPath(Name);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const auto Compile = [this, &Fixture](const TCHAR* What) -> bool
	{
		::UE::DreamShader::FDreamShaderError Error;
		const bool bCompiled = CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Error, /*bForce*/ false, /*bEphemeralThinCustom*/ false);
		AddInfo(FString::Printf(TEXT("%s: %s %s"), What, *Error.Code, *Error.Message));
		return TestTrue(What, bCompiled);
	};

	if (!Fixture.WriteSource(*this, MakeThinCustomSource(Name, TEXT("0.25"))) || !Compile(TEXT("The material builds")))
	{
		return false;
	}
	UDreamShaderMaterialInstance* Instance = LoadObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The material is a ThinCustom instance"), Instance))
	{
		return false;
	}
	const TStrongObjectPtr<UDreamShaderMaterialInstance> KeepInstance(Instance);

	const FString ExpectedStamp = MakeProjectRelativeSourcePath(Fixture.GetSourceFilePath());
	TestTrue(TEXT("The fixture source is stamped relative to the project"), IsPortableSourceStamp(ExpectedStamp));
	TestEqual(TEXT("The instance records its source the way the stamp does"), Instance->SourceFilePath, ExpectedStamp);
	TestEqual(TEXT("The metadata stamp"), GetGeneratedAssetSourceFile(Instance), ExpectedStamp);
	TestEqual(TEXT("The recorded source resolves to the source"), ResolveStampedSourcePath(Instance->SourceFilePath), Fixture.GetSourceFilePath());

	const TArray<FString> Directories = MachineDirectories();
	TestTrue(TEXT("The stamps were found in the metadata"), CheckPackageMetadata(*this, TEXT("built"), Instance->GetOutermost(), Directories) >= 4);
	CheckSavedFile(*this, TEXT("built"), Instance->GetOutermost(), Directories);

	// As an older DreamShader saved it: the building machine's absolute path in the instance itself.
	const FString SourceHash = GetGeneratedAssetSourceHash(Instance);
	TestTrue(TEXT("A freshly built instance is current"), IsGeneratedAssetSourceCurrent(Instance, Fixture.GetSourceFilePath(), SourceHash));
	Instance->SourceFilePath = Fixture.GetSourceFilePath();
	TestFalse(TEXT("An instance holding an absolute path is not current"), IsGeneratedAssetSourceCurrent(Instance, Fixture.GetSourceFilePath(), SourceHash));

	// The next compile of the unchanged source rebuilds it, once.
	if (!Compile(TEXT("The unchanged source compiles again")))
	{
		return false;
	}
	if (!TestTrue(TEXT("The instance is rebuilt in place"), LoadObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath) == Instance))
	{
		return false;
	}
	TestEqual(TEXT("The rebuild records the source machine-independently"), Instance->SourceFilePath, ExpectedStamp);
	TestEqual(TEXT("The rebuild keeps the source hash"), GetGeneratedAssetSourceHash(Instance), SourceHash);
	TestTrue(TEXT("The rebuilt instance is current again"), IsGeneratedAssetSourceCurrent(Instance, Fixture.GetSourceFilePath(), SourceHash));
	CheckPackageMetadata(*this, TEXT("rebuilt"), Instance->GetOutermost(), Directories);
	CheckSavedFile(*this, TEXT("rebuilt"), Instance->GetOutermost(), Directories);
	return true;
}

#endif
