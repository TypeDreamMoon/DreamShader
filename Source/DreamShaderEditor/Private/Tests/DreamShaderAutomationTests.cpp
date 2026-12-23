#include "Bridge/DreamShaderDivergenceNotice.h"
#include "Commandlet/DreamShaderCommandletRunner.h"
#include "DreamShaderDependencyGraphService.h"
#include "DreamShaderMaterialInstance.h"
#include "DreamShaderModule.h"
// ParseDreamShaderLang: the 1.x runtime parser is gone; legacy sources parse through the legacy front end.
#include "Lang/LangLegacy.h"
#include "Lang/LangParser.h"
#include "Lang/LangSource.h"
// GDreamShaderUndefinedDefineSentinel, so the build-key test can spell "this name was read while it
// had no value" the same way the preprocessor spells it, instead of hard-coding the literal.
#include "DreamShaderPreprocessor.h"
#include "DreamShaderSettings.h"
#include "DreamShaderTestCommon.h"
#include "DreamShaderTypes.h"
#include "DreamShaderVersionCompat.h"
#include "DreamShaderCompilerService.h"
// EstimateMaterialNodeSize / FLayoutNodeSize, so the layout test measures placed nodes by the same
// rule the placement pass used.
#include "DreamShaderGeneratedAssets.h"
// FDreamShaderProductResolution: the build key a compile would stamp, for the line-ending tests.
#include "DreamShaderCompilePipeline.h"
// The version-compatible material-expression helpers. (IsInlineInputMaskGraphStable and the test that used it,
// Compiler.Generate.GraphStableComponentMasks, left in 2.0: the 2.0 emitter never writes an inline mask, which
// Compiler2.Smoke.MaterialEndToEnd pins.)
#include "DreamShaderMaterialExpressionCompat.h"
#include "Preview/DreamShaderPreviewRenderer.h"

#include "AssetCompilingManager.h"
#include "Misc/ScopeExit.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Engine/Texture.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "ShaderCompiler.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
// FMaterialParameterInfo: Materials/MaterialParameters.h from UE 5.7, MaterialTypes.h before it.
// MaterialTypes.h still exists on 5.7 but is a deprecation stub, so neither spelling covers both.
#if DREAMSHADER_WITH_MATERIAL_PARAMETERS_HEADER
#include "Materials/MaterialParameters.h"
#else
#include "MaterialTypes.h"
#endif
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "MaterialEditingLibrary.h"
#include "Engine/Texture.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionSine.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDynamicParameter.h"
#include "Materials/MaterialExpressionFunctionInput.h"
// CreateOutputRerouteValue puts a named reroute between a value and the material property it drives,
// so GraphWritesMaterialOutputs has to walk through one to see which value actually won.
#include "Materials/MaterialExpressionNamedReroute.h"
// The math builtins added after the original nineteen, asserted on by MathBuiltinNodesExtended.
#include "Materials/MaterialExpressionArccosine.h"
#include "Materials/MaterialExpressionArcsine.h"
#include "Materials/MaterialExpressionArctangent.h"
#include "Materials/MaterialExpressionArctangent2.h"
#include "Materials/MaterialExpressionCrossProduct.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionLength.h"
#include "Materials/MaterialExpressionSmoothStep.h"
#include "Materials/MaterialExpressionSquareRoot.h"
#include "Materials/MaterialExpressionStep.h"
#include "Decompiler/DreamShaderGraphDecompiler.h"
#include "Decompiler/DreamShaderDecompileService.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ObjectTools.h"
#include "DreamShaderTextWireUtils.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::DreamShader::Editor::Private::Tests
{
	FString MakeUniqueTestAssetName(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	}

	FString GetAutomationSourceDirectory()
	{
		return FPaths::Combine(UE::DreamShader::GetSourceShaderDirectory(), TEXT("Tests"), TEXT("Automation"));
	}

	FString MakeAutomationSourcePath(const FString& FileName)
	{
		return UE::DreamShader::NormalizeSourceFilePath(FPaths::Combine(GetAutomationSourceDirectory(), FileName));
	}

	FString MakeAutomationObjectPath(const FString& AssetName)
	{
		return FString::Printf(TEXT("/Game/DreamShaderTests/Automation/%s.%s"), *AssetName, *AssetName);
	}

	bool WriteAutomationSourceFile(
		FAutomationTestBase& Test,
		const FString& FileName,
		const FString& SourceText,
		FString& OutSourceFilePath)
	{
		OutSourceFilePath = MakeAutomationSourcePath(FileName);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutSourceFilePath), true);
		if (!FFileHelper::SaveStringToFile(SourceText, *OutSourceFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			Test.AddError(FString::Printf(TEXT("Failed to write DreamShader automation source file '%s'."), *OutSourceFilePath));
			return false;
		}

		return true;
	}

	void AddExpectedNewAssetProbeWarnings(FAutomationTestBase& Test, const FString& ObjectPath)
	{
		// Negative occurrence count = suppress these new-asset probe messages if they fire, but do
		// not require them: UE 5.8 / Moon does not always emit the SkipPackage probe warning, and a
		// hard "expected 1, found 0" requirement makes the generate tests spuriously fail.
		Test.AddExpectedError(
			FString::Printf(TEXT("SkipPackage: %s"), *FPackageName::ObjectPathToPackageName(ObjectPath)),
			EAutomationExpectedErrorFlags::Contains, -1);
		Test.AddExpectedError(
			FString::Printf(TEXT("%s"), *ObjectPath),
			EAutomationExpectedErrorFlags::Contains, -1);
	}

	void AddExpectedAutomationCleanupWarnings(FAutomationTestBase& Test)
	{
		Test.AddExpectedError(TEXT("package was marked as deleted in editor, but has been modified on disk"), EAutomationExpectedErrorFlags::Contains, -1);
	}

	void DeleteSourceFileForAutomation(const FString& SourceFilePath)
	{
		if (!SourceFilePath.IsEmpty())
		{
			IFileManager::Get().Delete(*SourceFilePath, false, true);
		}
	}

	void DeleteAssetForAutomation(const FString& ObjectPath)
	{
		if (ObjectPath.IsEmpty())
		{
			return;
		}

		UObject* Object = LoadObject<UObject>(nullptr, *ObjectPath);
		if (!Object)
		{
			return;
		}

		TArray<UObject*> ObjectsToDelete;
		ObjectsToDelete.Add(Object);
		ObjectTools::DeleteObjectsUnchecked(ObjectsToDelete);
	}

	class FScopedDreamShaderAutomationArtifacts
	{
	public:
		void AddSourceFile(const FString& SourceFilePath)
		{
			SourceFilePaths.Add(SourceFilePath);
		}

		void AddObjectPath(const FString& ObjectPath)
		{
			ObjectPaths.Add(ObjectPath);
		}

		~FScopedDreamShaderAutomationArtifacts()
		{
			for (const FString& ObjectPath : ObjectPaths)
			{
				DeleteAssetForAutomation(ObjectPath);
			}

			for (const FString& SourceFilePath : SourceFilePaths)
			{
				DeleteSourceFileForAutomation(SourceFilePath);
			}
		}

	private:
		TArray<FString> SourceFilePaths;
		TArray<FString> ObjectPaths;
	};

	/** BlockName is the whole `Name=` value: `DreamShaderTests/Automation/M_X`, or a fixture's MakeLegacyAssetName. */
	FString MakeMinimalMaterialSourceNamed(const FString& BlockName)
	{
		return FString::Printf(TEXT(R"(
Shader(Name="%s")
{
    Properties = {
        vec3 Tint = vec3(1.0, 0.2, 0.2);
    }

    Settings = {
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint;
    }
}
)"), *BlockName);
	}

	FString MakeMinimalMaterialSource(const FString& AssetName)
	{
		return MakeMinimalMaterialSourceNamed(FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *AssetName));
	}

	// A Volume-domain material, the shape whose bUsedWithVolumetricCloud the domain supplies. Volume
	// materials have to be additive -- the engine rejects any other blend mode -- and the flag is
	// deliberately absent unless a caller asks for it, because the point of the test is that a source
	// never has to name it.
	FString MakeVolumeMaterialSource(const FString& AssetName, const TCHAR* UsedWithVolumetricCloud = nullptr)
	{
		const FString CloudSetting = UsedWithVolumetricCloud
			? FString::Printf(TEXT("\n        bUsedWithVolumetricCloud = \"%s\";"), UsedWithVolumetricCloud)
			: FString();

		return FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        vec3 Tint = vec3(0.4, 0.6, 1.0);
    }

    Settings = {
        Domain = "Volume";
        BlendMode = "Additive";%s
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint;
    }
}
)"), *AssetName, *CloudSetting);
	}

	FString MakeSharedHeaderSource()
	{
		return TEXT(R"(
Function ApplyAutomationTint(in vec3 color, in vec3 tint, out vec3 result) {
    result = color * tint;
}
)");
	}

	/** BlockName is the whole `Name=` value; see MakeMinimalMaterialSourceNamed. */
	FString MakeImportedFunctionSourceNamed(const FString& HeaderFileName, const FString& BlockName)
	{
		return FString::Printf(TEXT(R"(
import "%s";

ShaderFunction(Name="%s")
{
    Inputs = {
        vec3 InColor;
        vec3 InTint;
    }

    Outputs = {
        vec3 OutColor;
    }

    Graph = {
        ApplyAutomationTint(InColor, InTint, OutColor);
    }
}
)"), *HeaderFileName, *BlockName);
	}

	FString MakeImportedFunctionSource(const FString& HeaderFileName, const FString& AssetName)
	{
		return MakeImportedFunctionSourceNamed(HeaderFileName, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *AssetName));
	}

	/** BlockName is the whole `Name=` value; see MakeMinimalMaterialSourceNamed. */
	FString MakeSubstrateMaterialSourceNamed(const FString& BlockName)
	{
		return FString::Printf(TEXT(R"(
Shader(Name="%s")
{
    Outputs = {
        Substrate Surface;
        Base.FrontMaterial = Surface;
    }

    Graph = {
        Surface = Substrate.Unlit(EmissiveColor=vec3(0.1, 0.6, 1.0));
    }
}
)"), *BlockName);
	}

	FString MakeSubstrateMaterialSource(const FString& AssetName)
	{
		return MakeSubstrateMaterialSourceNamed(FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *AssetName));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderParserMinimalMaterialTest,
	"DreamShader.Compiler.Parser.MinimalMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The 1.x runtime parser is gone. The same minimal source parses through the legacy front end, and the
// facts the FTextShaderDefinition assertions named are read off FLegacyMigrationInfo and the synthesized tree by
// SummariseDreamShaderLegacyParse, the Parse corpus's reader.
bool FDreamShaderParserMinimalMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Lang;
	using namespace UE::DreamShader::Editor::Private::Tests;

	const FString Source = MakeMinimalMaterialSource(TEXT("M_ParserMinimal"));
	const FLangSourceText Text(TEXT("M_ParserMinimal.dsm"), Source);
	const FLangParseResult Result = ParseDreamShaderLang(Text, FLangParseOptions());
	if (!TestTrue(
			FString::Printf(TEXT("The legacy front end parses the minimal material: %s"),
				*FString::Join(GatherDreamShaderLangDiagnostics(Result.Diagnostics, ELangSeverity::Error), TEXT(" | "))),
			Result.Succeeded() && Result.Legacy.IsValid()))
	{
		return false;
	}

	const FLegacyParseSummary Summary = SummariseDreamShaderLegacyParse(Result, Source);
	TestEqual(TEXT("Shader name"), Summary.Name, FString(TEXT("DreamShaderTests/Automation/M_ParserMinimal")));
	const TPair<FString, FString>* Domain = Summary.Settings.FindByPredicate([](const TPair<FString, FString>& Setting)
	{
		return Setting.Key.Equals(TEXT("Domain"), ESearchCase::IgnoreCase);
	});
	if (TestNotNull(TEXT("Domain setting exists"), Domain))
	{
		TestEqual(TEXT("Domain setting"), Domain->Value, FString(TEXT("UI")));
	}
	TestEqual(TEXT("Output declaration count"), Summary.OutputDeclarations, 1);
	TestEqual(TEXT("Output binding count"), Summary.Outputs, 1);
	TestTrue(TEXT("Graph code is captured"), Summary.bCodeNotEmpty);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateMinimalMaterialTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Generate.MinimalMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// 1.x built this Graph material transiently. A Graph material always saves in 2.0, so the test compiles in a scratch
// package root (FDreamShaderCompile2Fixture) whose destructor deletes the source and every asset under it.
bool FDreamShaderGenerateMinimalMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("MinimalMaterial"), TEXT("Automation"), TEXT("dsm"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoMinimal"));
	const FString ObjectPath = Fixture.MakeObjectPath(AssetName);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

	if (!Fixture.WriteSource(*this, MakeMinimalMaterialSourceNamed(Fixture.MakeLegacyAssetName(AssetName))))
	{
		return false;
	}

	FString Message;
	const bool bGenerated = CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, true);
	if (!TestTrue(FString::Printf(TEXT("Material compile succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	// Not naming the object path in the message: the probe suppression above would swallow the failure with it.
	UMaterial* GeneratedMaterial = LoadObject<UMaterial>(nullptr, *ObjectPath);
	TestNotNull(TEXT("The compiled material loads from the fixture's package path."), GeneratedMaterial);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGraphWritesMaterialOutputsTest,
	"DreamShader.Compiler.Generate.GraphWritesMaterialOutputs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Shader may drive its material properties straight from Graph, with no Outputs block at all. The
// two things worth pinning are that the block really is optional, and that a repeated write behaves
// like every other Graph assignment -- the last one wins -- because that is what separates a Graph
// statement from an Outputs binding, which is order-free.
bool FDreamShaderGraphWritesMaterialOutputsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoOutputSink"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        VectorParameter Tint;
    }

    Settings = {
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Graph = {
        Base.EmissiveColor = vec3(1.0, 0.0, 0.0);
        Base.EmissiveColor = Tint.rgb;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("A material with no Outputs block generates: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UObject* GeneratedObject = LoadObject<UObject>(nullptr, *ObjectPath);
	UMaterial* Material = Cast<UMaterial>(GeneratedObject);
	if (!TestNotNull(
			FString::Printf(
				TEXT("The generated asset is a UMaterial (actual: %s)"),
				GeneratedObject ? *GeneratedObject->GetClass()->GetName() : TEXT("<null>")),
			Material))
	{
		return false;
	}

	FExpressionInput* EmissiveInput = Material->GetExpressionInputForProperty(MP_EmissiveColor);
	if (!TestNotNull(TEXT("EmissiveColor has an input"), EmissiveInput)
		|| !TestNotNull(TEXT("Graph drove EmissiveColor without an Outputs block"), EmissiveInput->Expression))
	{
		return false;
	}

	// Walking the reroute the generator inserts between a value and a material property: the test is
	// about which value won, not about how it is routed there.
	UMaterialExpression* DrivingExpression = EmissiveInput->Expression;
	for (int32 HopIndex = 0; HopIndex < 8 && DrivingExpression; ++HopIndex)
	{
		UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(DrivingExpression);
		if (!Usage || !Usage->Declaration)
		{
			break;
		}
		DrivingExpression = Usage->Declaration->Input.Expression;
	}

	TestTrue(
		FString::Printf(
			TEXT("The second write to Base.EmissiveColor is the one connected (found: %s)"),
			DrivingExpression ? *DrivingExpression->GetClass()->GetName() : TEXT("<null>")),
		DrivingExpression && DrivingExpression->IsA<UMaterialExpressionVectorParameter>());
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGraphMaterialOutputSinkRejectionsTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Generate.GraphMaterialOutputSinkRejections",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Four ways a 1.x source can misuse `Base`. The 1.x generator refused all four with sentences of its own. The legacy
// front end lowers `Base` to the entry's `inout material Base` parameter, so each case is now what the
// 2.0 rules make of it:
//   * a property driven from both the Outputs block and Graph: two writes to one attribute, and the later one wins
//     (the Outputs bindings follow the Graph statements in the entry body) -- no refusal;
//   * a Graph variable named Base: a local hiding a parameter, DSH4220;
//   * reading a material output back: a read of an attribute written earlier, which 2.0 allows -- no refusal;
//   * a value wider than its property: an assignment the binder refuses.
bool FDreamShaderGraphMaterialOutputSinkRejectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	AddExpectedAutomationCleanupWarnings(*this);

	struct FSinkCase
	{
		const TCHAR* Label;
		const TCHAR* NameSuffix;
		const TCHAR* Body;
		bool bCompiles;
		/** Asserted on a refusal when not empty. */
		const TCHAR* ExpectedCode;
	};

	const FSinkCase Cases[] =
	{
		{
			TEXT("a property driven from both the Outputs block and Graph"),
			TEXT("Conflict"),
			TEXT(R"(
    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = vec3(1.0, 0.0, 0.0);
        Base.EmissiveColor = vec3(0.0, 1.0, 0.0);
    }
)"),
			true,
			TEXT(""),
		},
		{
			TEXT("a Graph variable named Base"),
			TEXT("Shadow"),
			TEXT(R"(
    Graph = {
        float3 Base = vec3(1.0, 0.0, 0.0);
        Base.EmissiveColor = Base;
    }
)"),
			false,
			TEXT("DSH4220"),
		},
		{
			TEXT("reading a material output back"),
			TEXT("Read"),
			TEXT(R"(
    Graph = {
        Base.EmissiveColor = vec3(1.0, 0.0, 0.0);
        float3 Echo = Base.EmissiveColor;
        Base.OpacityMask = Echo.r;
    }
)"),
			true,
			TEXT(""),
		},
		{
			TEXT("a value wider than the property it is assigned to"),
			TEXT("TooWide"),
			TEXT(R"(
    Graph = {
        Base.EmissiveColor = vec3(1.0, 0.0, 0.0);
        Base.OpacityMask = vec3(1.0, 0.0, 0.0);
    }
)"),
			false,
			TEXT(""),
		},
	};

	for (const FSinkCase& Case : Cases)
	{
		const FString CaseAssetPrefix = FString(TEXT("M_AutoSinkBad")) + Case.NameSuffix;
		const FString AssetName = MakeUniqueTestAssetName(*CaseAssetPrefix);
		// A case that compiles writes a real asset (a Graph material always saves), so every case is cleaned up.
		const FString ObjectPath = MakeAutomationObjectPath(AssetName);
		Artifacts.AddObjectPath(ObjectPath);
		AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

		const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Settings = {
        Domain = "UI";
        ShadingModel = "Unlit";
    }
%s}
)"), *AssetName, Case.Body);

		FString SourceFilePath;
		if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
		{
			return false;
		}
		Artifacts.AddSourceFile(SourceFilePath);

		FString Message;
		const bool bCompiled = CompileDreamShaderTestMaterial(SourceFilePath, Message, true);
		TestEqual(
			FString::Printf(TEXT("%s: %s"), Case.Label, Case.bCompiles ? TEXT("compiles under the 2.0 rules") : TEXT("is refused")),
			bCompiled,
			Case.bCompiles);
		if (!bCompiled && !Case.bCompiles && FCString::Strlen(Case.ExpectedCode) > 0)
		{
			TestTrue(
				FString::Printf(TEXT("The refusal for %s is %s. Got: %s"), Case.Label, Case.ExpectedCode, *Message),
				Message.Contains(Case.ExpectedCode));
		}
		if (bCompiled != Case.bCompiles)
		{
			AddInfo(FString::Printf(TEXT("%s: the compile reported: %s"), Case.Label, *Message));
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateDsfWithImportTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Generate.DsfWithImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A material function always saves in 2.0, so the header and the function go into a scratch fixture whose destructor
// deletes both files and every asset under its package path.
bool FDreamShaderGenerateDsfWithImportTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FDreamShaderCompile2Fixture Fixture(TEXT("DsfWithImport"), TEXT("Automation"), TEXT("dsf"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString FunctionName = MakeUniqueTestAssetName(TEXT("F_AutoImport"));
	const FString HeaderFileName = FunctionName + TEXT("_Shared.dsh");
	const FString ObjectPath = Fixture.MakeObjectPath(FunctionName);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

	FString HeaderFilePath;
	if (!Fixture.WriteSiblingSource(*this, HeaderFileName, MakeSharedHeaderSource(), HeaderFilePath))
	{
		return false;
	}

	if (!Fixture.WriteSource(*this, MakeImportedFunctionSourceNamed(HeaderFileName, Fixture.MakeLegacyAssetName(FunctionName))))
	{
		return false;
	}

	FString Message;
	const bool bGenerated = CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Message, true);
	if (!TestTrue(FString::Printf(TEXT("Imported .dsf compile succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UMaterialFunction* GeneratedFunction = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	TestNotNull(TEXT("The compiled material function loads from the fixture's package path."), GeneratedFunction);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateSubstrateMaterialTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Generate.SubstrateMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// 1.x built this Graph material transiently; in 2.0 it saves, so it compiles in a scratch package root.
bool FDreamShaderGenerateSubstrateMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

#if DREAMSHADER_WITH_SUBSTRATE_BUILTINS
	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("SubstrateMaterial"), TEXT("Automation"), TEXT("dsm"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoSubstrate"));
	const FString ObjectPath = Fixture.MakeObjectPath(AssetName);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

	if (!Fixture.WriteSource(*this, MakeSubstrateMaterialSourceNamed(Fixture.MakeLegacyAssetName(AssetName))))
	{
		return false;
	}

	FString Message;
	const bool bGenerated = CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, true);
	if (!TestTrue(FString::Printf(TEXT("Substrate material compile succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UMaterial* GeneratedMaterial = LoadObject<UMaterial>(nullptr, *ObjectPath);
	TestNotNull(TEXT("The compiled Substrate material loads from the fixture's package path."), GeneratedMaterial);
#else
	AddInfo(TEXT("DreamShader Substrate builtins are not available for this Unreal Engine version; skipping the compile test."));
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderSourceHashSkipTest,
	"DreamShader.Compiler.SourceHash.SkipUnchangedMaterial",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderSourceHashSkipTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoHash"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), MakeMinimalMaterialSource(AssetName), SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString FirstMessage;
	if (!TestTrue(
		FString::Printf(TEXT("Initial material generation succeeds: %s"), *FirstMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, FirstMessage, true)))
	{
		return false;
	}

	FText SecondMessage;
	const bool bSkipped = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, SecondMessage, false);
	if (!TestTrue(FString::Printf(TEXT("Unchanged material generation succeeds: %s"), *UE::DreamShader::Editor::Private::ToInvariantWireString(SecondMessage)), bSkipped))
	{
		return false;
	}
	TestTrue(
		FString::Printf(TEXT("Unchanged source is skipped: %s"), *UE::DreamShader::Editor::Private::ToInvariantWireString(SecondMessage)),
		UE::DreamShader::Editor::Private::ToInvariantWireString(SecondMessage).Contains(TEXT("source hash is unchanged"), ESearchCase::IgnoreCase));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderCommandletCompileSingleSourceSmokeTest,
	"DreamShader.Commandlet.Compile.SingleSourceSmoke",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderCommandletCompileSingleSourceSmokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoCommandlet"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), MakeMinimalMaterialSource(AssetName), SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	TArray<FString> Tokens;
	TArray<FString> Switches;
	Switches.Add(TEXT("Force"));

	TMap<FString, FString> Params;
	Params.Add(TEXT("Source"), SourceFilePath);

	const bool bCompiled = RunDreamShaderCompileCommandlet(Tokens, Switches, Params);
	if (!TestTrue(TEXT("DreamShader compile commandlet runner succeeds."), bCompiled))
	{
		return false;
	}

	UMaterial* GeneratedMaterial = LoadObject<UMaterial>(nullptr, *ObjectPath);
	TestNotNull(FString::Printf(TEXT("Commandlet generated material loads from '%s'."), *ObjectPath), GeneratedMaterial);
	return true;
}

// Suppresses incidental log errors during generation. Laying out an if-statement material trips a
// benign engine SlowTask progress-frame ensure in LayoutGeneratedExpressions (Support.cpp ~4826)
// which would otherwise fail this test even though the generated graph is correct.
class FDreamShaderQuietAutomationTestBase : public FAutomationTestBase
{
public:
	FDreamShaderQuietAutomationTestBase(const FString& InName, bool bInComplexTask)
		: FAutomationTestBase(InName, bInComplexTask)
	{
	}

	virtual bool SuppressLogErrors() override { return true; }
	virtual bool SuppressLogWarnings() override { return true; }
};

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderTruthyConditionWiringTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Wiring.TruthyCondition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderTruthyConditionWiringTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// Asserts Graph-backend node shape (UMaterialExpressionIf), so pin the Graph backend — the
	// if/else source is expressible in the Instance backend and would otherwise route there.
	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_Truthy"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        ScalarParameter Sign = -1.0;
    }

    Settings = {
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        vec3 Color = vec3(0.0, 0.0, 0.0);
        if (Sign) {
            Color = vec3(1.0, 0.0, 0.0);
        } else {
            Color = vec3(0.0, 1.0, 0.0);
        }
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated material loads"), Material))
	{
		return false;
	}

	UMaterialExpressionIf* IfExpression = nullptr;
	for (auto&& ExpressionPtr : Material->GetExpressions())
	{
		if (UMaterialExpressionIf* Candidate = Cast<UMaterialExpressionIf>(ExpressionPtr))
		{
			IfExpression = Candidate;
			break;
		}
	}
	if (!TestNotNull(TEXT("Material contains a Material If node"), IfExpression))
	{
		return false;
	}

	// `if (Sign)` is truthy == (Sign != 0): the then-branch must be selected for any non-zero Sign
	// (both Sign > 0 and Sign < 0), so the If node wires the SAME (then) value to AGreaterThanB and
	// ALessThanB. Before the fix, truthy was treated as Sign > 0 and ALessThanB pointed at the else
	// value, so negative conditions wrongly selected the else branch.
	TestTrue(TEXT("If A>B is connected"), IfExpression->AGreaterThanB.Expression != nullptr);
	TestTrue(TEXT("If A<B is connected"), IfExpression->ALessThanB.Expression != nullptr);
	TestTrue(
		TEXT("truthy: A<B selects the same then-value as A>B (non-zero -> then-branch)"),
		IfExpression->ALessThanB.Expression == IfExpression->AGreaterThanB.Expression);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderRoundTripMaterialTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.MaterialDecompiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderRoundTripMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// These assertions describe graph-backend node shapes; pin the backend against reroutes.
	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_RoundTrip"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        VectorParameter BaseColor = float4(0.8, 0.4, 0.2, 1.0) [
            Group="Surface";
        ];
        ScalarParameter Roughness = 0.55;
    }

    Settings = {
        Domain = "Surface";
        ShadingModel = "DefaultLit";
        BlendMode = "Opaque";
    }

    Outputs = {
        float3 Color;
        float Rough;
        Base.BaseColor = Color;
        Base.Roughness = Rough;
    }

    Graph = {
        Color = BaseColor.rgb;
        Rough = Roughness;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated material loads"), Material))
	{
		return false;
	}

	// Decompile the generated material back to DreamShaderLang source.
	FString DecompiledSource;
	FString DecompileError;
	const bool bDecompiled = GetGraphDecompiler().DecompileMaterial(
		Material, TEXT("Decompiled/M_RoundTrip"), DecompiledSource, DecompileError);
	if (!TestTrue(FString::Printf(TEXT("Decompile succeeds: %s"), *DecompileError), bDecompiled))
	{
		return false;
	}
	TestFalse(TEXT("Decompiled source is non-empty"), DecompiledSource.IsEmpty());

	// The round-trip property: the decompiled output must be valid DreamShaderLang that re-parses.
	// This is the only automated coverage of the decompiler's parameter-reuse and material-setting
	// emission paths, so a malformed export (e.g. duplicate parameter declarations) is caught here.
	// The 1.x text decompiler still writes a `.dsm`, and a `.dsm` parses through the legacy front end.
	const UE::DreamShader::Lang::FLangSourceText ReparseText(TEXT("Decompiled/M_RoundTrip.dsm"), DecompiledSource);
	const UE::DreamShader::Lang::FLangParseResult Reparsed =
		UE::DreamShader::Lang::ParseDreamShaderLang(ReparseText, UE::DreamShader::Lang::FLangParseOptions());
	TestTrue(
		FString::Printf(TEXT("Decompiled source re-parses: %s"),
			*FString::Join(GatherDreamShaderLangDiagnostics(Reparsed.Diagnostics, UE::DreamShader::Lang::ELangSeverity::Error), TEXT(" | "))),
		Reparsed.Succeeded());
	TestTrue(TEXT("Decompiled source declares a parameter"), DecompiledSource.Contains(TEXT("Parameter")));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderRoundTripSubstrateMaterialTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.SubstrateMaterialRegenerates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Substrate material's shading is driven by its FrontMaterial tree, so the UMaterial's ShadingModel
// enum stays at its default (DefaultLit) -- it does not describe the surface. The decompiler used to
// emit that enum verbatim, producing ShadingModel="DefaultLit" alongside Base.FrontMaterial, which the
// generator rejects ("Base.FrontMaterial requires ShadingModel=Substrate or none"). So a decompiled
// Substrate material would not round-trip. The existing round-trip test only re-PARSES the decompiled
// source; this failure is at GENERATE time, so it needs a re-generate. (Requires r.Substrate=True.)
bool FDreamShaderRoundTripSubstrateMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// Substrate materials generate through the Graph backend (the decomposed node path).
	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_SubstrateSrc"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), MakeSubstrateMaterialSource(AssetName), SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Substrate material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated Substrate material loads"), Material))
	{
		return false;
	}

	// Decompile to a fresh automation-path name so the re-generated asset is registered for cleanup.
	const FString ReAssetName = MakeUniqueTestAssetName(TEXT("M_SubstrateRoundTrip"));
	const FString ReObjectPath = MakeAutomationObjectPath(ReAssetName);
	Artifacts.AddObjectPath(ReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ReObjectPath);

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Substrate decompile succeeds: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(Material, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReAssetName), DecompiledSource, DecompileError)))
	{
		return false;
	}

	// The fix: a FrontMaterial material decompiles to ShadingModel="Substrate", not the misleading
	// DefaultLit enum, so it satisfies the generator's Base.FrontMaterial rule.
	TestTrue(TEXT("Decompiled Substrate material binds Base.FrontMaterial."), DecompiledSource.Contains(TEXT("Base.FrontMaterial")));
	TestTrue(TEXT("Decompiled Substrate ShadingModel is \"Substrate\"."), DecompiledSource.Contains(TEXT("ShadingModel = \"Substrate\"")));
	TestFalse(TEXT("Decompiled Substrate ShadingModel is not the material's default DefaultLit enum."), DecompiledSource.Contains(TEXT("ShadingModel = \"DefaultLit\"")));

	// The real round-trip: the decompiled source must re-GENERATE. This is the check the reported bug
	// failed -- a re-parse alone would have passed while generation still errored.
	FString ReSourceFilePath;
	if (!WriteAutomationSourceFile(*this, ReAssetName + TEXT(".dsm"), DecompiledSource, ReSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(ReSourceFilePath);

	FString ReMessage;
	TestTrue(
		FString::Printf(TEXT("Decompiled Substrate source re-generates: %s"), *ReMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(ReSourceFilePath, ReMessage, true));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderVolumeDomainVolumetricCloudUsageTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.VolumeDomainVolumetricCloudUsage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Domain="Volume" supplies bUsedWithVolumetricCloud, so no source has to write it by hand. That makes
// the flag's default domain-derived rather than the UMaterial class default, and decompile has to
// agree about which value may be left out: it used to compare against the CDO, so a Volume material
// with the flag OFF decompiled to a source that said nothing about it, and regenerating that source
// switched the flag back on.
bool FDreamShaderVolumeDomainVolumetricCloudUsageTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// The default ThinCustom backend hands back a memory-only UDreamShaderMaterialInstance over a
	// hidden base; this test reads a UMaterial's usage flag and decompiles it, so it wants the
	// visible node graph.
	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;

	// A source that never mentions the flag: the domain has to supply it.
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_VolumeCloud"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), MakeVolumeMaterialSource(AssetName), SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Volume material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated Volume material loads"), Material))
	{
		return false;
	}
	TestTrue(
		TEXT("Domain=\"Volume\" turns bUsedWithVolumetricCloud on without the source asking."),
		Material->GetUsageByFlag(MATUSAGE_VolumetricCloud));

	// On a Volume material, true is the value the domain would have given anyway, so decompile has
	// nothing to say about it.
	const FString ReAssetName = MakeUniqueTestAssetName(TEXT("M_VolumeCloudRoundTrip"));
	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Volume decompile succeeds: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(Material, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReAssetName), DecompiledSource, DecompileError)))
	{
		return false;
	}
	TestTrue(TEXT("Decompiled Volume material keeps Domain=\"Volume\"."), DecompiledSource.Contains(TEXT("Domain = \"Volume\"")));
	TestFalse(
		TEXT("Decompile omits bUsedWithVolumetricCloud when it matches the domain's default."),
		DecompiledSource.Contains(TEXT("bUsedWithVolumetricCloud")));

	// The other direction: a fog-only Volume material turns the flag back off explicitly, and that
	// has to survive decompile -- against the CDO it would have been mistaken for the default and
	// dropped, and regenerating would have switched the flag on again.
	const FString FogAssetName = MakeUniqueTestAssetName(TEXT("M_VolumeFog"));
	const FString FogObjectPath = MakeAutomationObjectPath(FogAssetName);
	Artifacts.AddObjectPath(FogObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, FogObjectPath);

	FString FogSourceFilePath;
	if (!WriteAutomationSourceFile(
		*this,
		FogAssetName + TEXT(".dsm"),
		MakeVolumeMaterialSource(FogAssetName, TEXT("false")),
		FogSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(FogSourceFilePath);

	FString FogMessage;
	if (!TestTrue(
		FString::Printf(TEXT("Fog-only Volume material generation succeeds: %s"), *FogMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(FogSourceFilePath, FogMessage, true)))
	{
		return false;
	}

	UMaterial* FogMaterial = LoadObject<UMaterial>(nullptr, *FogObjectPath);
	if (!TestNotNull(TEXT("Generated fog-only Volume material loads"), FogMaterial))
	{
		return false;
	}
	TestFalse(
		TEXT("An explicit bUsedWithVolumetricCloud=\"false\" overrides the domain's default."),
		FogMaterial->GetUsageByFlag(MATUSAGE_VolumetricCloud));

	const FString FogReAssetName = MakeUniqueTestAssetName(TEXT("M_VolumeFogRoundTrip"));
	const FString FogReObjectPath = MakeAutomationObjectPath(FogReAssetName);
	Artifacts.AddObjectPath(FogReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, FogReObjectPath);

	FString FogDecompiledSource;
	FString FogDecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Fog-only Volume decompile succeeds: %s"), *FogDecompileError),
		GetGraphDecompiler().DecompileMaterial(FogMaterial, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *FogReAssetName), FogDecompiledSource, FogDecompileError)))
	{
		return false;
	}
	TestTrue(
		TEXT("Decompile writes bUsedWithVolumetricCloud = false for a fog-only Volume material."),
		FogDecompiledSource.Contains(TEXT("bUsedWithVolumetricCloud = false;")));

	// The round trip that used to lose the flag: regenerate from the decompiled source and read it back.
	FString FogReSourceFilePath;
	if (!WriteAutomationSourceFile(*this, FogReAssetName + TEXT(".dsm"), FogDecompiledSource, FogReSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(FogReSourceFilePath);

	FString FogReMessage;
	if (!TestTrue(
		FString::Printf(TEXT("Decompiled fog-only Volume source re-generates: %s"), *FogReMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(FogReSourceFilePath, FogReMessage, true)))
	{
		return false;
	}

	UMaterial* FogReMaterial = LoadObject<UMaterial>(nullptr, *FogReObjectPath);
	if (!TestNotNull(TEXT("Re-generated fog-only Volume material loads"), FogReMaterial))
	{
		return false;
	}
	TestFalse(
		TEXT("bUsedWithVolumetricCloud survives a UMaterial -> .dsm -> UMaterial round trip."),
		FogReMaterial->GetUsageByFlag(MATUSAGE_VolumetricCloud));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderRoundTripSwitchTypedAppendTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.SwitchTypedAppendRegenerates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Three decompiler sizing/escaping bugs that only show up at re-GENERATE time, all reachable from one
// graph (they were found together on LGUI's LexUI_RectBlock / LexUI_ImageAndFont):
//   1. Switch-style nodes report no output value type, so the "assume float4" fallback oversized them.
//      An Append of such a value plus one more component was emitted as `float5(...)` -- not a type.
//   2. VertexColor was typed from output 0 (the RGB pin) while the alpha pin's mask was appended as a
//      swizzle, producing `.a` on a three-component value.
//   3. Comment / #Region text carrying a newline was written raw into a "..." literal, splitting the
//      directive across two lines.
bool FDreamShaderRoundTripSwitchTypedAppendTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_SwitchAppendSrc"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Settings = {
        Domain = "Surface";
        ShadingModel = "Unlit";
        BlendMode = "Translucent";
    }

    Outputs = {
        float3 Color;
        float Alpha;
        Base.EmissiveColor = Color;
        Base.Opacity = Alpha;
    }

    Graph = {
        float3 VertexRgb = (UE.Expression(Class="VertexColor", OutputType="float4")).rgb;
        float VertexAlpha = (UE.Expression(Class="VertexColor", OutputType="float4")).a;
        float3 Dimmed = (VertexRgb * 0.5);
        float3 Selected = UE.Expression(Class="StaticSwitch", OutputType="float3", True=Dimmed, False=VertexRgb, Value=true);
        float4 Combined = float4(Selected, VertexAlpha);
        Color = Combined.rgb;
        Alpha = Combined.a;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Switch/append material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated switch/append material loads"), Material))
	{
		return false;
	}

	// Stand in for a comment authored in the material editor (the decompiler skips its own
	// "DreamShader: " layout chrome, so only a hand-authored comment exercises the emission path).
	// Multi-line comment text is the common case and used to be written raw into the "..." literal.
	if (UMaterialExpressionComment* Comment = NewObject<UMaterialExpressionComment>(Material, NAME_None, RF_Transactional))
	{
		Comment->Text = TEXT("Vertex color split\nacross two lines");
		Comment->MaterialExpressionEditorX = -600;
		Comment->MaterialExpressionEditorY = -200;
		Comment->SizeX = 900;
		Comment->SizeY = 600;
		Material->GetExpressionCollection().AddComment(Comment);
	}

	const FString ReAssetName = MakeUniqueTestAssetName(TEXT("M_SwitchAppendRoundTrip"));
	const FString ReObjectPath = MakeAutomationObjectPath(ReAssetName);
	Artifacts.AddObjectPath(ReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ReObjectPath);

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Switch/append decompile succeeds: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(Material, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReAssetName), DecompiledSource, DecompileError)))
	{
		return false;
	}

	TestFalse(TEXT("Decompiled source has no float5 constructor."), DecompiledSource.Contains(TEXT("float5(")));
	TestTrue(TEXT("Decompiled VertexColor is typed float4 so its alpha swizzle is valid."), DecompiledSource.Contains(TEXT("Class=\"VertexColor\", OutputType=\"float4\"")));
	TestTrue(TEXT("Decompiled comment text escapes its newline."), DecompiledSource.Contains(TEXT("Comment(Name=\"Vertex color split\\nacross two lines\"")));

	FString ReSourceFilePath;
	if (!WriteAutomationSourceFile(*this, ReAssetName + TEXT(".dsm"), DecompiledSource, ReSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(ReSourceFilePath);

	FString ReMessage;
	TestTrue(
		FString::Printf(TEXT("Decompiled switch/append source re-generates: %s"), *ReMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(ReSourceFilePath, ReMessage, true));

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderRoundTripCustomAdditionalOutputTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.CustomAdditionalOutputRegenerates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Unreal turns a Custom node's additional outputs into `inout` parameters of the generated function,
// so the code body may only assign to outputs the node declares. A node feeding two outputs is
// emitted once per output, and only the emission carrying Output="..." used to declare the extra one
// -- the other node compiled to "use of undeclared identifier" at shader-compile time, well after
// generation reported success. Every emission must carry the full declaration.
bool FDreamShaderRoundTripCustomAdditionalOutputTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_CustomOutputsSrc"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"DSM(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Settings = {
        Domain = "Surface";
        ShadingModel = "Unlit";
        BlendMode = "Translucent";
    }

    Outputs = {
        float3 Color;
        float Alpha;
        Base.EmissiveColor = Color;
        Base.Opacity = Alpha;
    }

    Graph = {
        float4 Packed = UE.Expression(
            Class="Custom",
            OutputType="float4",
            Code="Extra = UV.x; return float4(UV, 0.0, 1.0);",
            Description="Packer",
            AdditionalOutputs="((OutputName=\"Extra\",OutputType=CMOT_Float1))",
            UV=UE.Expression(Class="TextureCoordinate", OutputType="float2"));
        float Extra = UE.Expression(
            Class="Custom",
            OutputType="float4",
            Code="Extra = UV.x; return float4(UV, 0.0, 1.0);",
            Description="Packer",
            Output="Extra",
            AdditionalOutputs="((OutputName=\"Extra\",OutputType=CMOT_Float1))",
            UV=UE.Expression(Class="TextureCoordinate", OutputType="float2"));
        Color = Packed.rgb;
        Alpha = Extra;
    }
}
)DSM"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Custom additional-output material generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated Custom additional-output material loads"), Material))
	{
		return false;
	}

	const FString ReAssetName = MakeUniqueTestAssetName(TEXT("M_CustomOutputsRoundTrip"));
	const FString ReObjectPath = MakeAutomationObjectPath(ReAssetName);
	Artifacts.AddObjectPath(ReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ReObjectPath);

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Custom additional-output decompile succeeds: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(Material, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReAssetName), DecompiledSource, DecompileError)))
	{
		return false;
	}

	TestTrue(TEXT("Decompiled Custom node declares its additional output."), DecompiledSource.Contains(TEXT("OutputName=\\\"Extra\\\",OutputType=CMOT_Float1")));
	TestFalse(TEXT("Reading the secondary output does not rewrite the node's own OutputType."), DecompiledSource.Contains(TEXT("Class=\"Custom\", OutputType=\"float\"")));

	FString ReSourceFilePath;
	if (!WriteAutomationSourceFile(*this, ReAssetName + TEXT(".dsm"), DecompiledSource, ReSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(ReSourceFilePath);

	FString ReMessage;
	if (!TestTrue(
		FString::Printf(TEXT("Decompiled Custom additional-output source re-generates: %s"), *ReMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(ReSourceFilePath, ReMessage, true)))
	{
		return false;
	}

	UMaterial* RegeneratedMaterial = LoadObject<UMaterial>(nullptr, *ReObjectPath);
	if (!TestNotNull(TEXT("Regenerated Custom additional-output material loads"), RegeneratedMaterial))
	{
		return false;
	}

	int32 CustomNodeCount = 0;
	for (auto&& ExpressionPtr : RegeneratedMaterial->GetExpressions())
	{
		UMaterialExpressionCustom* CustomExpression = Cast<UMaterialExpressionCustom>(ExpressionPtr);
		if (!CustomExpression)
		{
			continue;
		}

		++CustomNodeCount;
		TestEqual(TEXT("Regenerated Custom node keeps its own float4 return type."), static_cast<int32>(CustomExpression->OutputType.GetValue()), static_cast<int32>(CMOT_Float4));
		if (TestEqual(TEXT("Regenerated Custom node declares exactly one additional output."), CustomExpression->AdditionalOutputs.Num(), 1))
		{
			TestEqual(TEXT("Regenerated additional output keeps its name."), CustomExpression->AdditionalOutputs[0].OutputName.ToString(), FString(TEXT("Extra")));
			TestEqual(TEXT("Regenerated additional output keeps its own type."), static_cast<int32>(CustomExpression->AdditionalOutputs[0].OutputType.GetValue()), static_cast<int32>(CMOT_Float1));
		}
	}
	TestTrue(TEXT("Regenerated material has at least one Custom node."), CustomNodeCount > 0);

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderRoundTripStaticBoolFunctionInputTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.StaticBoolFunctionInputRegenerates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A StaticBool function input with a default: Unreal ignores PreviewValue for static-bool inputs and
// compiles whatever is wired to the Preview pin, so the default has to materialize as a StaticBool
// node. The decompiler also has to keep the type token distinct -- "bool" declares a scalar pin, which
// would silently turn the input into a float and reject every static-bool value passed to it.
bool FDreamShaderRoundTripStaticBoolFunctionInputTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString FunctionName = MakeUniqueTestAssetName(TEXT("F_StaticBoolSrc"));
	const FString ObjectPath = MakeAutomationObjectPath(FunctionName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
ShaderFunction(Name="DreamShaderTests/Automation/%s")
{
    Inputs = {
        float3 Color;
        opt StaticBool UseDimmed = false;
    }

    Outputs = {
        float3 Result;
    }

    Graph = {
        float3 Dimmed = (Color * 0.5);
        Result = UE.Expression(Class="StaticSwitch", OutputType="float3", True=Dimmed, False=Color, Value=UseDimmed);
    }
}
)"), *FunctionName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, FunctionName + TEXT(".dsf"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("StaticBool function generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterialFunction* GeneratedFunction = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated StaticBool function loads"), GeneratedFunction))
	{
		return false;
	}

	const FString ReFunctionName = MakeUniqueTestAssetName(TEXT("F_StaticBoolRoundTrip"));
	const FString ReObjectPath = MakeAutomationObjectPath(ReFunctionName);
	Artifacts.AddObjectPath(ReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ReObjectPath);

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("StaticBool function decompile succeeds: %s"), *DecompileError),
		GetGraphDecompiler().DecompileFunction(
			GeneratedFunction,
			FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReFunctionName),
			EDreamShaderDecompiledFunctionKind::Function,
			DecompiledSource,
			DecompileError)))
	{
		return false;
	}

	TestTrue(TEXT("Decompiled input keeps the StaticBool type token."), DecompiledSource.Contains(TEXT("opt StaticBool UseDimmed = false")));
	TestFalse(TEXT("Decompiled input is not downgraded to a scalar bool pin."), DecompiledSource.Contains(TEXT("opt bool UseDimmed")));

	FString ReSourceFilePath;
	if (!WriteAutomationSourceFile(*this, ReFunctionName + TEXT(".dsf"), DecompiledSource, ReSourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(ReSourceFilePath);

	FString ReMessage;
	if (!TestTrue(
		FString::Printf(TEXT("Decompiled StaticBool function re-generates: %s"), *ReMessage),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(ReSourceFilePath, ReMessage, true)))
	{
		return false;
	}

	// The default has to survive as a node on the Preview pin, not just as PreviewValue.
	UMaterialFunction* RegeneratedFunction = LoadObject<UMaterialFunction>(nullptr, *ReObjectPath);
	if (!TestNotNull(TEXT("Regenerated StaticBool function loads"), RegeneratedFunction))
	{
		return false;
	}

	bool bFoundStaticBoolInput = false;
	for (auto&& ExpressionPtr : RegeneratedFunction->GetExpressions())
	{
		UMaterialExpressionFunctionInput* FunctionInput = Cast<UMaterialExpressionFunctionInput>(ExpressionPtr);
		if (!FunctionInput || FunctionInput->InputName != FName(TEXT("UseDimmed")))
		{
			continue;
		}

		bFoundStaticBoolInput = true;
		TestEqual(TEXT("Regenerated input is a StaticBool function input."), static_cast<int32>(FunctionInput->InputType.GetValue()), static_cast<int32>(FunctionInput_StaticBool));
		TestTrue(TEXT("Regenerated StaticBool input keeps its default."), FunctionInput->bUsePreviewValueAsDefault != 0);
		TestNotNull(TEXT("Regenerated StaticBool default is a node on the Preview pin."), FunctionInput->Preview.GetTracedInput().Expression);
	}
	TestTrue(TEXT("Regenerated function exposes the UseDimmed input."), bFoundStaticBoolInput);

	return true;
}

namespace UE::DreamShader::Editor::Private::Tests
{
	template <typename TExpressionClass>
	int32 CountMaterialExpressionsOfClass(UMaterial* Material)
	{
		int32 Count = 0;
		if (Material)
		{
			for (auto&& ExpressionPtr : Material->GetExpressions())
			{
				if (Cast<TExpressionClass>(ExpressionPtr))
				{
					++Count;
				}
			}
		}
		return Count;
	}

	// Count by exact class name -- lets a data-driven test assert across many parameter node types
	// without pulling in a header per UMaterialExpression* subclass.
	int32 CountMaterialExpressionsOfClassName(UMaterial* Material, const TCHAR* ClassName)
	{
		int32 Count = 0;
		if (Material && ClassName)
		{
			for (auto&& ExpressionPtr : Material->GetExpressions())
			{
				if (ExpressionPtr && ExpressionPtr->GetClass()->GetName() == ClassName)
				{
					++Count;
				}
			}
		}
		return Count;
	}

	// True when the named input pin of the first node of ClassName is connected to another expression.
	bool IsNamedInputConnected(UMaterial* Material, const TCHAR* ClassName, const TCHAR* InputName)
	{
		if (!Material || !ClassName || !InputName)
		{
			return false;
		}
		for (auto&& ExpressionPtr : Material->GetExpressions())
		{
			UMaterialExpression* Expression = ExpressionPtr;
			if (!Expression || Expression->GetClass()->GetName() != ClassName)
			{
				continue;
			}
			for (int32 InputIndex = 0; InputIndex < 32; ++InputIndex)
			{
				FExpressionInput* Input = Expression->GetInput(InputIndex);
				if (!Input)
				{
					break;
				}
				if (Expression->GetInputName(InputIndex).ToString().Equals(InputName, ESearchCase::IgnoreCase))
				{
					return Input->Expression != nullptr;
				}
			}
		}
		return false;
	}

	bool GenerateAndLoadMaterial(
		FAutomationTestBase& Test,
		FScopedDreamShaderAutomationArtifacts& Artifacts,
		const FString& AssetName,
		const FString& Source,
		UMaterial*& OutMaterial)
	{
		// This helper loads the result as a UMaterial, which only the Graph backend produces. Pin it so
		// graph-shape tests do not depend on a source's domain/content happening to be inexpressible in
		// the Instance backend (which would route it to a UMaterialInstance and return null here).
		FScopedDreamShaderGraphBackendPin GraphPin;

		const FString ObjectPath = MakeAutomationObjectPath(AssetName);
		Artifacts.AddObjectPath(ObjectPath);
		AddExpectedNewAssetProbeWarnings(Test, ObjectPath);
		AddExpectedAutomationCleanupWarnings(Test);

		FString SourceFilePath;
		if (!WriteAutomationSourceFile(Test, AssetName + TEXT(".dsm"), Source, SourceFilePath))
		{
			return false;
		}
		Artifacts.AddSourceFile(SourceFilePath);

		FString Message;
		if (!Test.TestTrue(
			FString::Printf(TEXT("Material generation succeeds: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
		{
			return false;
		}

		OutMaterial = LoadObject<UMaterial>(nullptr, *ObjectPath);
		return Test.TestNotNull(TEXT("Generated material loads"), OutMaterial);
	}
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderArithmeticNodeTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Graph.ArithmeticNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderArithmeticNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_Arith"));
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        vec3 Tint = vec3(0.8, 0.4, 0.2);
        float A = 0.5;
        float B = 0.25;
    }

    Settings = { Domain = "UI"; ShadingModel = "Unlit"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float Sum = A + B;
        Color = Tint * Sum;
    }
}
)"), *AssetName);

	UMaterial* Material = nullptr;
	if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
	{
		return false;
	}

	TestTrue(TEXT("'+' generates an Add node"), CountMaterialExpressionsOfClass<UMaterialExpressionAdd>(Material) >= 1);
	TestTrue(TEXT("'*' generates a Multiply node"), CountMaterialExpressionsOfClass<UMaterialExpressionMultiply>(Material) >= 1);
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderMathBuiltinNodeTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Graph.MathBuiltinNodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderMathBuiltinNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_Math"));
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        float Phase = 0.5;
    }

    Settings = { Domain = "UI"; ShadingModel = "Unlit"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float Wave = sin(Phase);
        Color = vec3(Wave, Wave, Wave);
    }
}
)"), *AssetName);

	UMaterial* Material = nullptr;
	if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
	{
		return false;
	}

	TestTrue(TEXT("'sin' generates a Sine node"), CountMaterialExpressionsOfClass<UMaterialExpressionSine>(Material) >= 1);
	return true;
}

// The builtins added after the original nineteen. Two things are worth pinning that the older test
// above does not reach: the four names whose pins are NOT called "Input" (step and atan2 are Y/X,
// cross is A/B, smoothstep is Min/Max/Value), because a wrong pin name fails at generation with a
// "could not bind input" diagnostic rather than at parse; and reflect/refract, which are the only
// builtins with no node of their own and instead leave a subgraph of arithmetic nodes behind.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderMathBuiltinExtendedNodeTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Graph.MathBuiltinNodesExtended",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderMathBuiltinExtendedNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_MathExt"));
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        float Phase = 0.5;
        vec3  Dir   = vec3(1.0, 0.0, 0.0);
        vec3  Nrm   = vec3(0.0, 1.0, 0.0);
    }

    Settings = { Domain = "UI"; ShadingModel = "Unlit"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float Gate   = step(0.25, Phase);
        float Ramp   = smoothstep(0.0, 1.0, Phase);
        float Len    = length(Dir);
        vec3  Side   = cross(Dir, Nrm);
        float Ang    = atan2(Phase, Len);
        float Curved = asin(Ramp) + acos(Ramp) + atan(Ang);
        vec3  Bounce = reflect(Dir, Nrm);
        vec3  Bent   = refract(Dir, Nrm, 0.66);
        Color = (Side + Bounce + Bent) * (Gate + Curved);
    }
}
)"), *AssetName);

	UMaterial* Material = nullptr;
	if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
	{
		return false;
	}

	TestTrue(TEXT("'step' generates a Step node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionStep>(Material) >= 1);
	TestTrue(TEXT("'smoothstep' generates a SmoothStep node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionSmoothStep>(Material) >= 1);
	TestTrue(TEXT("'length' generates a Length node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionLength>(Material) >= 1);
	TestTrue(TEXT("'cross' generates a CrossProduct node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionCrossProduct>(Material) >= 1);
	TestTrue(TEXT("'asin' generates an Arcsine node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionArcsine>(Material) >= 1);
	TestTrue(TEXT("'acos' generates an Arccosine node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionArccosine>(Material) >= 1);
	TestTrue(TEXT("'atan' generates an Arctangent node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionArctangent>(Material) >= 1);
	TestTrue(TEXT("'atan2' generates an Arctangent2 node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionArctangent2>(Material) >= 1);

	// reflect and refract have no node of their own. refract is the only builtin that reaches for an
	// If node, so its presence is what distinguishes the refract lowering from the reflect one.
	TestTrue(TEXT("'refract' lowers to a subgraph containing an If node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionIf>(Material) >= 1);
	TestTrue(TEXT("'refract' lowers to a subgraph containing a SquareRoot node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionSquareRoot>(Material) >= 1);
	// reflect wires one DotProduct, refract another; neither call shares operands with the other, so
	// the reuse cache cannot collapse them.
	TestTrue(TEXT("'reflect' and 'refract' each wire their own DotProduct"),
		CountMaterialExpressionsOfClass<UMaterialExpressionDotProduct>(Material) >= 2);

	return true;
}

// Arity is checked before anything else, so a wrong count on one of the new builtins has to report
// the builtin's own message rather than falling through to "Unknown Graph function".
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderMathBuiltinExtendedArityTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Graph.MathBuiltinNodesExtendedArity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderMathBuiltinExtendedArityTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_MathExtArity"));
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = { float Phase = 0.5; }

    Settings = { Domain = "UI"; ShadingModel = "Unlit"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float Gate = step(Phase);
        Color = vec3(Gate, Gate, Gate);
    }
}
)"), *AssetName);

	FScopedDreamShaderGraphBackendPin GraphPin;
	Artifacts.AddObjectPath(MakeAutomationObjectPath(AssetName));

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	TestFalse(TEXT("A one-argument 'step' does not compile."),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true));
	// The 1.x generator's sentence ("Math function 'step' expects exactly 2 arguments.") retired with it. The binder
	// checks a builtin's arity before anything else and reports it as DSH4224 ("'step' takes 2 arguments and 1 were
	// given"), never as an unknown function.
	TestTrue(
		FString::Printf(TEXT("The failure is step's arity (DSH4224), not an unknown function. Got: %s"), *Message),
		Message.Contains(TEXT("DSH4224")));
	return true;
}

// Generation half of the parameter-expression coverage (the parse half lives in
// DreamShaderParameterTests.cpp). Declares parameters with AND without inline defaults, references
// them in the graph, and asserts the matching UMaterialExpression*Parameter nodes are created --
// pinning both "the parameter generates its node" and the "default is optional" contract end to end.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderParameterNodeGenerationTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Parameters.NodeCreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderParameterNodeGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	// These assertions describe graph-backend node shapes; pin the backend against reroutes.
	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_Params"));
	// Scal and Vec are declared WITHOUT `= value` on purpose (optional-default contract), and both are referenced so
	// lazy materialization actually creates the nodes.
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        ScalarParameter Scal [Group="Gen"; SortPriority=10;];
        VectorParameter Vec [Group="Gen"; SortPriority=20;];
    }

    Settings = { Domain = "Surface"; ShadingModel = "Unlit"; BlendMode = "Opaque"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Vec.rgb * Scal;
    }
}
)"), *AssetName);

	UMaterial* Material = nullptr;
	if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
	{
		return false;
	}

	TestEqual(TEXT("ScalarParameter declared without a default generates exactly one node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionScalarParameter>(Material), 1);
	TestEqual(TEXT("VectorParameter declared without a default generates exactly one node"),
		CountMaterialExpressionsOfClass<UMaterialExpressionVectorParameter>(Material), 1);

	// DynamicParameter has no 2.0 spelling: since 2.0 a 1.x source that declares one is
	// refused with DSH3253 instead of generating the node. A `.dss` still reaches the class through UE.Expression.
	{
		const FString RefusedName = MakeUniqueTestAssetName(TEXT("M_ParamsDynamic"));
		Artifacts.AddObjectPath(MakeAutomationObjectPath(RefusedName));
		const FString RefusedSource = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        DynamicParameter Dyn = float4(0.1, 0.2, 0.3, 1.0) [Group="Gen"; SortPriority=30;];
    }

    Settings = { Domain = "Surface"; ShadingModel = "Unlit"; BlendMode = "Opaque"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Dyn.rgb;
    }
}
)"), *RefusedName);

		FString RefusedPath;
		if (WriteAutomationSourceFile(*this, RefusedName + TEXT(".dsm"), RefusedSource, RefusedPath))
		{
			Artifacts.AddSourceFile(RefusedPath);
			FString Message;
			TestFalse(TEXT("A DynamicParameter property does not compile from a 1.x source"), CompileDreamShaderTestMaterial(RefusedPath, Message, true));
			TestTrue(FString::Printf(TEXT("The refusal is DSH3253. Got: %s"), *Message), Message.Contains(TEXT("DSH3253")));
		}
	}
	return true;
}

// Generation coverage for the "miscellaneous" parameter node types beyond Scalar/Vector/Dynamic.
// Each type is declared (with or without an inline default) and referenced so lazy materialization
// creates its node; the test asserts the matching UMaterialExpression*Parameter class is generated.
// This pins the parameter-cluster fixes (CurveAtlasRow scalar-default no longer aborts; the
// TextureSample family seeds a default texture) and guards the rest from regression.
// Texture-OBJECT and asset-required types (TextureObject/Collection/SparseVolume*, RVT) are out of
// scope here: they output a texture object or need a bound asset to be usable, which the
// node-creation axis cannot exercise cleanly -- they are tracked as follow-ups in the findings doc.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderOtherParameterNodeGenerationTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Parameters.OtherNodeCreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderOtherParameterNodeGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	// These assertions describe graph-backend node shapes; pin the backend against reroutes.
	FScopedDreamShaderGraphBackendPin BackendPin;

	struct FOtherParameterCase
	{
		const TCHAR* NodeType;        // DSL keyword
		const TCHAR* Default;         // inline default literal, or nullptr to declare without one
		const TCHAR* RefExpr;         // graph expression that references the parameter and yields a vec3
		const TCHAR* ExpectedClass;   // expected UMaterialExpression subclass name; nullptr = refused with DSH3253
	};

	// DoubleVector, CurveAtlasRow and FontSample have no 2.0 spelling: since 2.0 a 1.x
	// source that declares one is refused with DSH3253 rather than generating the node.
	static const FOtherParameterCase Cases[] = {
		{ TEXT("DoubleVectorParameter"),        TEXT("float4(1, 2, 3, 4)"),    TEXT("P.rgb"),   nullptr },
		{ TEXT("CurveAtlasRowParameter"),       TEXT("float3(0.5, 0.5, 0.5)"), TEXT("P"),       nullptr },
		{ TEXT("ChannelMaskParameter"),         nullptr,                       TEXT("vec3(P)"), TEXT("MaterialExpressionChannelMaskParameter") },
		{ TEXT("StaticComponentMaskParameter"), TEXT("float4(1, 1, 0, 0)"),    TEXT("P.rgb"),   TEXT("MaterialExpressionStaticComponentMaskParameter") },
		{ TEXT("TextureSampleParameter2D"),     nullptr,                       TEXT("P.rgb"),   TEXT("MaterialExpressionTextureSampleParameter2D") },
		{ TEXT("FontSampleParameter"),          nullptr,                       TEXT("P.rgb"),   nullptr },
	};

	FScopedDreamShaderAutomationArtifacts Artifacts;
	for (const FOtherParameterCase& Case : Cases)
	{
		const FString AssetName = MakeUniqueTestAssetName(TEXT("M_OtherParam"));
		const FString DefaultClause = Case.Default ? FString::Printf(TEXT(" = %s"), Case.Default) : FString();
		const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = { %s P%s [Group="Gen";]; }
    Settings = { Domain = "Surface"; ShadingModel = "Unlit"; BlendMode = "Opaque"; }
    Outputs = { vec3 Color; Base.EmissiveColor = Color; }
    Graph = { Color = %s; }
}
)"), *AssetName, Case.NodeType, *DefaultClause, Case.RefExpr);

		if (!Case.ExpectedClass)
		{
			Artifacts.AddObjectPath(MakeAutomationObjectPath(AssetName));
			FString SourceFilePath;
			if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
			{
				continue;
			}
			Artifacts.AddSourceFile(SourceFilePath);

			FString Message;
			TestFalse(
				*FString::Printf(TEXT("%s does not compile from a 1.x source"), Case.NodeType),
				CompileDreamShaderTestMaterial(SourceFilePath, Message, true));
			TestTrue(
				*FString::Printf(TEXT("%s is refused with DSH3253. Got: %s"), Case.NodeType, *Message),
				Message.Contains(TEXT("DSH3253")));
			continue;
		}

		UMaterial* Material = nullptr;
		if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
		{
			// GenerateAndLoadMaterial already recorded the failure; keep going so every type is covered.
			continue;
		}

		TestEqual(
			*FString::Printf(TEXT("%s generates exactly one %s node"), Case.NodeType, Case.ExpectedClass),
			CountMaterialExpressionsOfClassName(Material, Case.ExpectedClass),
			1);
	}

	return true;
}

// Parameter input-wiring call form: a parameter that owns input pins can be configured from the Graph
// with Param(InputPin = expr). Generation only succeeds if each named argument resolves to a real
// input pin and is wired, so this both exercises and pins that path (ChannelMask Input + texture
// sample Coordinates), asserting the pins end up connected.
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderParameterInputWiringTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Parameters.InputWiring",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderParameterInputWiringTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;

	// These assertions describe graph-backend node shapes; pin the backend against reroutes.
	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_ParamInputs"));
	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        VectorParameter Col = float4(0.8, 0.4, 0.2, 1.0) [Group="T";];
        ChannelMaskParameter Msk [Group="T";];
        TextureSampleParameterCube TexCube [Group="T";];
    }
    Settings = { Domain = "Surface"; ShadingModel = "Unlit"; BlendMode = "Opaque"; }
    Outputs = { vec3 Color; Base.EmissiveColor = Color; }
    Graph = {
        float3 dir = float3(0.0, 0.0, 1.0);
        Color = vec3(Msk(Input = Col)) + TexCube(Coordinates = dir).rgb;
    }
}
)"), *AssetName);

	UMaterial* Material = nullptr;
	if (!GenerateAndLoadMaterial(*this, Artifacts, AssetName, Source, Material))
	{
		return false;
	}

	TestTrue(TEXT("ChannelMaskParameter Input pin is wired by Msk(Input=...)"),
		IsNamedInputConnected(Material, TEXT("MaterialExpressionChannelMaskParameter"), TEXT("Input")));
	TestTrue(TEXT("TextureSampleParameterCube Coordinates pin is wired by TexCube(Coordinates=...)"),
		IsNamedInputConnected(Material, TEXT("MaterialExpressionTextureSampleParameterCube"), TEXT("Coordinates")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateInstanceBackendTest,
	"DreamShader.Compiler.Generate.InstanceAlias",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 6 (the flip): Backend="Instance" is a deprecation-window ALIAS for ThinCustom. The legacy
// graphless-host generator is unreachable; an explicit Instance source now generates the thin chain
// (hidden base carrying the real graph + thin instance with an empty Instance-backend model), and
// parameters/settings resolve natively through the base.
bool FDreamShaderGenerateInstanceBackendTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoInstanceAlias"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        ScalarParameter Boost = 0.5;
        VectorParameter Tint = float4(1.0, 0.5, 0.25, 1.0);
        const float K = 2.0;
    }

    Settings = {
        Backend = "Instance";
        ShadingModel = "Unlit";
        BlendMode = "Opaque";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint.rgb * Boost * K;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("Instance-alias generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Instance-alias material exists in memory."), Instance))
	{
		return false;
	}

	// The thin chain, not the legacy graphless host: empty Instance-backend model, parented to the
	// per-material hidden base.
	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to a real base UMaterial."), Base))
	{
		TestTrue(TEXT("Parent is the ThinCustom hidden base."), Base->GetName().StartsWith(TEXT("MB_DreamThinBase_")));
		TestEqual(TEXT("Blend mode lands on the base."), Base->BlendMode, BLEND_Opaque);
		TestTrue(TEXT("Shading model lands on the base."), Base->GetShadingModels().HasShadingModel(MSM_Unlit));
	}

	float BoostValue = 0.0f;
	TestTrue(TEXT("Scalar parameter resolves natively through the chain."),
		Instance->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Boost")), BoostValue) && FMath::IsNearlyEqual(BoostValue, 0.5f));
	FLinearColor TintValue = FLinearColor::Black;
	TestTrue(TEXT("Vector parameter resolves natively through the chain."),
		Instance->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Tint")), TintValue));
	float KValue = 0.0f;
	TestFalse(TEXT("Const property does not become a parameter."),
		Instance->GetScalarParameterValue(FMaterialParameterInfo(TEXT("K")), KValue));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomBackendTest,
	"DreamShader.Compiler.Generate.ThinCustomBackend",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderGenerateThinCustomBackendTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustom"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	// Materialized generation (the Ephemeral opt-in defaults false below) hides the base as a subobject INSIDE the
	// instance's package -- there is no separate sibling asset. BaseSiblingObjectPath is the path such a
	// sibling WOULD have had before convergence; the test asserts below that it never reaches disk.
	const FString BaseSiblingObjectPath = MakeAutomationObjectPath(FString::Printf(TEXT("MB_DreamThinBase_%s"), *AssetName));
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        ScalarParameter Boost = 0.5;
        VectorParameter Tint = float4(1.0, 0.5, 0.25, 1.0);
    }

    Settings = {
        Backend = "ThinCustom";
        ShadingModel = "Unlit";
        BlendMode = "Opaque";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint.rgb * Boost;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom material generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = LoadObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(FString::Printf(TEXT("Generated ThinCustom instance loads from '%s'."), *ObjectPath), Instance))
	{
		return false;
	}

	// The instance is a THIN material instance of a real base UMaterial: its own Instance-backend
	// model stays empty (no per-property Custom injection, no synthesized parameter data), so the
	// engine compiles and enumerates the base's real graph natively. This is what distinguishes the
	// convergence path from the Instance backend.
	TestTrue(TEXT("Instance forces a static permutation (root of its own shader map)."), Instance->HasOverridenBaseProperties());

	UMaterial* Base = Cast<UMaterial>(Instance->Parent);
	if (TestNotNull(TEXT("Instance is parented to a real base UMaterial."), Base))
	{
		TestTrue(TEXT("Parent is the ThinCustom hidden base."), Base->GetName().StartsWith(TEXT("MB_DreamThinBase_")));
		TestTrue(TEXT("The base carries a real material graph (Multiply from the Graph block)."),
			CountMaterialExpressionsOfClass<UMaterialExpressionMultiply>(Base) >= 1);

		// Convergence: the base is a hidden subobject of the instance -- it shares the instance's
		// package (so it cooks and loads with it, with no cross-package parent import to lose), is not
		// an independently browsable asset, and leaves NO separate MB_ sibling behind on disk.
		TestEqual(TEXT("Base is a subobject of the instance."),
			Base->GetOuter(), static_cast<UObject*>(Instance));
		TestEqual(TEXT("Base shares the instance's package."),
			Base->GetOutermost(), Instance->GetOutermost());
		TestFalse(TEXT("Base is not an independently browsable asset."), Base->IsAsset());
		TestTrue(TEXT("Instance package reached disk."),
			FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(ObjectPath)));
		TestFalse(TEXT("No separate base sibling asset was written to disk."),
			FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(BaseSiblingObjectPath)));
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderThinCustomVsGraphParityTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Render.ThinCustomVsGraphParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage-1 acceptance gate for the ThinCustom convergence backend: the SAME shader body generated
// through the Graph backend (a visible UMaterial) and through ThinCustom (hidden base + thin
// instance, rendering through the instance's own static-permutation shader map) must produce
// pixel-identical frames on the real RHI. Anything short of that -- a broken fall-through in the
// instance resource, a parameter that failed to bind by name, a shading-model/blend-mode mismatch on
// the base -- shows up as a pixel difference here.
bool FDreamShaderThinCustomVsGraphParityTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	if (GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipping ThinCustom-vs-Graph render parity: no usable RHI (-nullrhi). Run without -nullrhi for the full pixel comparison."));
		return true;
	}

	FScopedDreamShaderAutomationArtifacts Artifacts;
	AddExpectedAutomationCleanupWarnings(*this);

	// One shared body per case, generated twice: only the Backend setting differs between the twins.
	// FlatParams exercises by-name scalar/vector parameter binding on an Unlit surface; UvTexture adds
	// UE.TexCoord + a texture-object parameter + SampleTexture2D so interpolator allocation and the
	// texture-sampling path must also match (Stage 2); LitAttributes routes the whole surface through
	// Base.MaterialAttributes on a DefaultLit material so the lit pipeline and the
	// MakeMaterialAttributes path must also match (Stage 5).
	struct FParityCase
	{
		const TCHAR* CaseName;
		const TCHAR* PropertiesBlock;
		const TCHAR* SettingsBlock;
		const TCHAR* OutputsBlock;
		const TCHAR* GraphBlock;
	};
	const FParityCase ParityCases[] =
	{
		{
			TEXT("FlatParams"),
			TEXT("        ScalarParameter Boost = 0.75;\n        VectorParameter Tint = float4(0.1, 0.9, 0.35, 1.0);"),
			TEXT("        ShadingModel = \"Unlit\";\n        BlendMode = \"Opaque\";"),
			TEXT("        vec3 Color;\n        Base.EmissiveColor = Color;"),
			TEXT("        Color = Tint.rgb * Boost;")
		},
		{
			TEXT("UvTexture"),
			TEXT("        TextureObjectParameter BaseMap = \"/Engine/EngineResources/DefaultTexture\";\n        ScalarParameter Boost = 1.0;"),
			TEXT("        ShadingModel = \"Unlit\";\n        BlendMode = \"Opaque\";"),
			TEXT("        vec3 Color;\n        Base.EmissiveColor = Color;"),
			TEXT("        float2 uv = UE.TexCoord(Index=0);\n        float4 texel = SampleTexture2D(BaseMap, uv);\n        Color = vec3(0.08 * (uv.x + texel.r), 0.55 + 0.35 * uv.y, 0.15) * Boost;")
		},
		{
			TEXT("LitAttributes"),
			TEXT("        VectorParameter Tint = float4(0.15, 0.8, 0.3, 1.0);\n        ScalarParameter Rough = 0.4;"),
			TEXT("        ShadingModel = \"DefaultLit\";\n        BlendMode = \"Opaque\";"),
			TEXT("        MaterialAttributes Attrs;\n        Base.MaterialAttributes = Attrs;"),
			TEXT("        Attrs.BaseColor = Tint.rgb;\n        Attrs.Roughness = Rough;")
		},
	};

	const auto MakeParitySource = [](const FString& AssetName, const TCHAR* Backend, const FParityCase& Case)
	{
		return FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
%s
    }

    Settings = {
        Backend = "%s";
%s
    }

    Outputs = {
%s
    }

    Graph = {
%s
    }
}
)"), *AssetName, Case.PropertiesBlock, Backend, Case.SettingsBlock, Case.OutputsBlock, Case.GraphBlock);
	};

	const int32 RenderSize = 256;
	const TCHAR* RenderMesh = TEXT("sphere");
	const float RenderYaw = -157.5f;
	const float RenderPitch = -11.25f;
	UE::DreamShader::Editor::Private::FDreamShaderPreviewRenderContext RenderContext;

	for (const FParityCase& Case : ParityCases)
	{
		UMaterialInterface* Twins[2] = { nullptr, nullptr };
		const TCHAR* TwinBackends[2] = { TEXT("Graph"), TEXT("ThinCustom") };
		const FString TwinAssetNames[2] =
		{
			MakeUniqueTestAssetName(*FString::Printf(TEXT("M_Parity%sGraph"), Case.CaseName)),
			MakeUniqueTestAssetName(*FString::Printf(TEXT("M_Parity%sThin"), Case.CaseName)),
		};

		for (int32 TwinIndex = 0; TwinIndex < 2; ++TwinIndex)
		{
			const FString& AssetName = TwinAssetNames[TwinIndex];
			const FString ObjectPath = MakeAutomationObjectPath(AssetName);
			Artifacts.AddObjectPath(ObjectPath);
			AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

			FString SourceFilePath;
			if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), MakeParitySource(AssetName, TwinBackends[TwinIndex], Case), SourceFilePath))
			{
				return false;
			}
			Artifacts.AddSourceFile(SourceFilePath);

			FString Message;
			if (!TestTrue(
				FString::Printf(TEXT("[%s] %s twin generation succeeds: %s"), Case.CaseName, TwinBackends[TwinIndex], *Message),
				::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true)))
			{
				return false;
			}

			Twins[TwinIndex] = LoadObject<UMaterialInterface>(nullptr, *ObjectPath);
			if (!TestNotNull(FString::Printf(TEXT("[%s] %s twin loads from '%s'."), Case.CaseName, TwinBackends[TwinIndex], *ObjectPath), Twins[TwinIndex]))
			{
				return false;
			}
		}

		// The ThinCustom twin must actually be the thin instance chain -- otherwise the comparison
		// would silently degrade into Graph-vs-Graph.
		UDreamShaderMaterialInstance* ThinInstance = Cast<UDreamShaderMaterialInstance>(Twins[1]);
		if (!TestNotNull(FString::Printf(TEXT("[%s] ThinCustom twin is a UDreamShaderMaterialInstance."), Case.CaseName), ThinInstance))
		{
			return false;
		}
		TestNotNull(FString::Printf(TEXT("[%s] ThinCustom twin is parented to its hidden base."), Case.CaseName), Cast<UMaterial>(ThinInstance->Parent.Get()));

		// Both shader maps must be fully compiled before pixels mean anything.
		const auto FinishTwinCompilation = [&Twins]()
		{
			TArray<UObject*> CompileObjects;
			CompileObjects.Add(Twins[0]);
			CompileObjects.Add(Twins[1]);
			FAssetCompilingManager::Get().FinishCompilationForObjects(CompileObjects);
			if (GShaderCompilingManager)
			{
				GShaderCompilingManager->FinishAllCompilation();
			}
			FlushRenderingCommands();
		};
		FinishTwinCompilation();

		// Render both twins through the identical offscreen path. A throwaway warm-up render per twin
		// first: material resources/shader maps are allocated lazily on first render, and the finish-
		// compile after the warm-up drains whatever that first render queued, so the measured frame
		// renders the real shader instead of the default-material fallback.
		TArray<FColor> TwinPixels[2];
		for (int32 TwinIndex = 0; TwinIndex < 2; ++TwinIndex)
		{
			FString RenderError;
			TArray<FColor> WarmupPixels;
			if (!TestTrue(
				FString::Printf(TEXT("[%s] %s twin warm-up render succeeds: %s"), Case.CaseName, TwinBackends[TwinIndex], *RenderError),
				RenderContext.RenderFramePixels(Twins[TwinIndex], RenderSize, RenderSize, RenderMesh, RenderYaw, RenderPitch, WarmupPixels, RenderError)))
			{
				return false;
			}

			FinishTwinCompilation();

			if (!TestTrue(
				FString::Printf(TEXT("[%s] %s twin render succeeds: %s"), Case.CaseName, TwinBackends[TwinIndex], *RenderError),
				RenderContext.RenderFramePixels(Twins[TwinIndex], RenderSize, RenderSize, RenderMesh, RenderYaw, RenderPitch, TwinPixels[TwinIndex], RenderError)))
			{
				return false;
			}
		}

		if (!TestEqual(FString::Printf(TEXT("[%s] Both twins produced the same pixel count."), Case.CaseName), TwinPixels[1].Num(), TwinPixels[0].Num()))
		{
			return false;
		}

		// Sanity before parity: the frame must actually contain our green-dominant emissive. This is
		// what separates "both twins render the same broken default-material checkerboard" (would pass
		// a naive diff) from "both twins render the intended shader".
		{
			int32 GreenDominantPixels = 0;
			uint64 SumR = 0, SumG = 0, SumB = 0;
			for (const FColor& Pixel : TwinPixels[0])
			{
				SumR += Pixel.R;
				SumG += Pixel.G;
				SumB += Pixel.B;
				if (Pixel.G > Pixel.R + 30 && Pixel.G > Pixel.B + 30)
				{
					++GreenDominantPixels;
				}
			}
			const int32 PixelCount = FMath::Max(TwinPixels[0].Num(), 1);
			const FColor CenterPixel = TwinPixels[0][(RenderSize / 2) * RenderSize + (RenderSize / 2)];
			AddInfo(FString::Printf(
				TEXT("[%s] Graph twin frame stats: avg RGB=(%d,%d,%d), center=(%d,%d,%d), %d green-dominant pixels."),
				Case.CaseName,
				int32(SumR / PixelCount), int32(SumG / PixelCount), int32(SumB / PixelCount),
				CenterPixel.R, CenterPixel.G, CenterPixel.B,
				GreenDominantPixels));

			const bool bShowsEmissive = GreenDominantPixels > (TwinPixels[0].Num() / 20);
			if (!bShowsEmissive)
			{
				// Dump both frames for offline inspection before failing -- a bit-identical pair that
				// does not show the material means BOTH chains rendered the same wrong thing.
				for (int32 TwinIndex = 0; TwinIndex < 2; ++TwinIndex)
				{
					TArray<FColor> PngColors = TwinPixels[TwinIndex];
					for (FColor& Color : PngColors)
					{
						Color.A = 255;
					}
					TArray64<uint8> PngData;
					FImageUtils::PNGCompressImageArray(RenderSize, RenderSize, TArrayView64<const FColor>(PngColors.GetData(), PngColors.Num()), PngData);
					const FString DumpPath = FPaths::ProjectSavedDir() / TEXT("DreamShaderTests") / FString::Printf(TEXT("Parity_%s_%s.png"), Case.CaseName, TwinBackends[TwinIndex]);
					FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(PngData.GetData(), PngData.Num()), *DumpPath);
					AddInfo(FString::Printf(TEXT("Dumped %s twin frame to '%s'."), TwinBackends[TwinIndex], *DumpPath));
				}
			}
			TestTrue(
				FString::Printf(TEXT("[%s] Graph twin frame shows the green emissive sphere (%d green-dominant pixels)."), Case.CaseName, GreenDominantPixels),
				bShowsEmissive);
		}

		// Pixel parity with a small tolerance: the two shader maps are equivalent but separately
		// translated/compiled, so allow LSB-level float/rounding differences while failing on anything
		// a human could see.
		{
			constexpr int32 ChannelTolerance = 2;
			int32 OffendingPixels = 0;
			int32 MaxChannelDifference = 0;
			for (int32 PixelIndex = 0; PixelIndex < TwinPixels[0].Num(); ++PixelIndex)
			{
				const FColor& A = TwinPixels[0][PixelIndex];
				const FColor& B = TwinPixels[1][PixelIndex];
				const int32 PixelDifference = FMath::Max3(
					FMath::Abs(int32(A.R) - int32(B.R)),
					FMath::Abs(int32(A.G) - int32(B.G)),
					FMath::Abs(int32(A.B) - int32(B.B)));
				MaxChannelDifference = FMath::Max(MaxChannelDifference, PixelDifference);
				if (PixelDifference > ChannelTolerance)
				{
					++OffendingPixels;
				}
			}

			const int32 AllowedOffenders = TwinPixels[0].Num() / 1000; // 0.1%
			TestTrue(
				FString::Printf(
					TEXT("[%s] ThinCustom renders identically to its Graph twin (%d of %d pixels beyond tolerance %d, max channel difference %d)."),
					Case.CaseName, OffendingPixels, TwinPixels[0].Num(), ChannelTolerance, MaxChannelDifference),
				OffendingPixels <= AllowedOffenders);
			AddInfo(FString::Printf(
				TEXT("[%s] ThinCustom-vs-Graph parity: %d/%d pixels beyond tolerance %d, max channel difference %d."),
				Case.CaseName, OffendingPixels, TwinPixels[0].Num(), ChannelTolerance, MaxChannelDifference));
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderMTestToonRoundTripRenderTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.MTestToonRenderParity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// End-to-end round-trip fidelity gate for the real hand-authored Substrate toon material M_Test_Toon:
// decompile it to a .dsm, regenerate a fresh twin from that source, and require the twin to render
// pixel-identically to the original through the same offscreen thumbnail path as the ThinCustom-vs-Graph
// parity test. This exercises both the ShadingModel="Substrate" fix and the renamed-channel swizzle fix
// on a genuinely complex asset. Self-contained: only depends on M_Test_Toon existing in this project;
// skips cleanly under -nullrhi or where the asset is absent (plugin dropped into another project).
bool FDreamShaderMTestToonRoundTripRenderTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	if (GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipping M_Test_Toon round-trip render parity: no usable RHI (run without -nullrhi)."));
		return true;
	}

	// "阿芙" via code points so this source file stays ASCII-clean.
	const FString CjkFolder = FString::Chr(TCHAR(0x963F)) + FString::Chr(TCHAR(0x8299));
	const FString OriginalPath = FString::Printf(TEXT("/Game/Render/Character/%s/NewToonMaterials/M_Test_Toon.M_Test_Toon"), *CjkFolder);
	UMaterial* OriginalMaterial = LoadObject<UMaterial>(nullptr, *OriginalPath);
	if (!OriginalMaterial)
	{
		AddInfo(FString::Printf(TEXT("Skipping M_Test_Toon round-trip: '%s' is not present in this project."), *OriginalPath));
		return true;
	}

	FScopedDreamShaderAutomationArtifacts Artifacts;
	AddExpectedAutomationCleanupWarnings(*this);

	// Decompile the real material, then regenerate a transient twin from the emitted .dsm -- the true
	// round trip. If the renamed-channel swizzle regressed, the ".m" suffix would re-appear and this
	// regeneration would fail with an invalid-swizzle error, so generation success is itself a guard.
	const FString ReAssetName = MakeUniqueTestAssetName(TEXT("M_MTestToonRoundTrip"));
	const FString ReObjectPath = MakeAutomationObjectPath(ReAssetName);
	Artifacts.AddObjectPath(ReObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ReObjectPath);

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("M_Test_Toon decompiles: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(OriginalMaterial, FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *ReAssetName), DecompiledSource, DecompileError)))
	{
		return false;
	}

	// Explicit regression assertions for the two decompiler fixes under test.
	TestTrue(TEXT("Decompiled M_Test_Toon binds Base.FrontMaterial with ShadingModel=\"Substrate\"."),
		DecompiledSource.Contains(TEXT("ShadingModel = \"Substrate\"")));
	TestFalse(TEXT("Decompiled M_Test_Toon emits no invalid renamed-channel swizzle (\".m\")."),
		DecompiledSource.Contains(TEXT(".m,")) || DecompiledSource.Contains(TEXT(".m ")) || DecompiledSource.Contains(TEXT(".m)")));

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, ReAssetName + TEXT(".dsm"), DecompiledSource, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Decompiled M_Test_Toon re-generates (0 errors): %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true)))
	{
		return false;
	}

	UMaterialInterface* Materials[2] = { nullptr, nullptr };
	const TCHAR* Labels[2] = { TEXT("Original"), TEXT("RoundTripTwin") };
	Materials[0] = OriginalMaterial;
	Materials[1] = LoadObject<UMaterialInterface>(nullptr, *ReObjectPath);
	if (!TestNotNull(FString::Printf(TEXT("Round-trip twin loads from '%s'."), *ReObjectPath), Materials[1]))
	{
		return false;
	}

	const int32 RenderSize = 256;
	const TCHAR* RenderMesh = TEXT("sphere");
	const float RenderYaw = -157.5f;
	const float RenderPitch = -11.25f;
	UE::DreamShader::Editor::Private::FDreamShaderPreviewRenderContext RenderContext;

	const auto FinishCompile = [&Materials]()
	{
		TArray<UObject*> Objects;
		Objects.Add(Materials[0]);
		Objects.Add(Materials[1]);
		FAssetCompilingManager::Get().FinishCompilationForObjects(Objects);
		if (GShaderCompilingManager)
		{
			GShaderCompilingManager->FinishAllCompilation();
		}
		FlushRenderingCommands();
	};
	FinishCompile();

	TArray<FColor> Pixels[2];
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FString RenderError;
		TArray<FColor> Warmup;
		if (!TestTrue(FString::Printf(TEXT("%s warm-up render succeeds: %s"), Labels[Index], *RenderError),
			RenderContext.RenderFramePixels(Materials[Index], RenderSize, RenderSize, RenderMesh, RenderYaw, RenderPitch, Warmup, RenderError)))
		{
			return false;
		}
		FinishCompile();
		if (!TestTrue(FString::Printf(TEXT("%s render succeeds: %s"), Labels[Index], *RenderError),
			RenderContext.RenderFramePixels(Materials[Index], RenderSize, RenderSize, RenderMesh, RenderYaw, RenderPitch, Pixels[Index], RenderError)))
		{
			return false;
		}
	}

	// Always dump both frames for offline / screenshot inspection.
	for (int32 Index = 0; Index < 2; ++Index)
	{
		TArray<FColor> PngColors = Pixels[Index];
		for (FColor& Color : PngColors)
		{
			Color.A = 255;
		}
		TArray64<uint8> PngData;
		FImageUtils::PNGCompressImageArray(RenderSize, RenderSize, TArrayView64<const FColor>(PngColors.GetData(), PngColors.Num()), PngData);
		const FString DumpPath = FPaths::ProjectSavedDir() / TEXT("DreamShaderTests") / FString::Printf(TEXT("MTestToon_%s.png"), Labels[Index]);
		FFileHelper::SaveArrayToFile(TArrayView64<const uint8>(PngData.GetData(), PngData.Num()), *DumpPath);
		AddInfo(FString::Printf(TEXT("Dumped %s frame to '%s'."), Labels[Index], *DumpPath));
	}

	if (!TestEqual(TEXT("Both frames share a pixel count."), Pixels[1].Num(), Pixels[0].Num()))
	{
		return false;
	}

	// Sentinel: the frame must actually show the material sphere, not just the (44,44,48) clear color --
	// otherwise a pair of empty frames would sail through a naive diff (as a -run= commandlet does).
	{
		const FColor ClearColor(44, 44, 48);
		int32 ForegroundPixels = 0;
		for (const FColor& Pixel : Pixels[0])
		{
			const int32 D = FMath::Max3(
				FMath::Abs(int32(Pixel.R) - int32(ClearColor.R)),
				FMath::Abs(int32(Pixel.G) - int32(ClearColor.G)),
				FMath::Abs(int32(Pixel.B) - int32(ClearColor.B)));
			if (D > 8)
			{
				++ForegroundPixels;
			}
		}
		AddInfo(FString::Printf(TEXT("Original frame foreground pixels (>8 from clear color): %d/%d."), ForegroundPixels, Pixels[0].Num()));
		if (!TestTrue(
			FString::Printf(TEXT("Original frame actually shows the material sphere (%d foreground pixels)."), ForegroundPixels),
			ForegroundPixels > Pixels[0].Num() / 20))
		{
			return false;
		}
	}

	// Round-trip parity: original vs regenerated twin. The two are separately translated/compiled shader
	// maps, so allow LSB-level tolerance while failing on anything a human could see.
	{
		constexpr int32 ChannelTolerance = 2;
		int32 OffendingPixels = 0;
		int32 MaxChannelDifference = 0;
		for (int32 PixelIndex = 0; PixelIndex < Pixels[0].Num(); ++PixelIndex)
		{
			const FColor& A = Pixels[0][PixelIndex];
			const FColor& B = Pixels[1][PixelIndex];
			const int32 PixelDifference = FMath::Max3(
				FMath::Abs(int32(A.R) - int32(B.R)),
				FMath::Abs(int32(A.G) - int32(B.G)),
				FMath::Abs(int32(A.B) - int32(B.B)));
			MaxChannelDifference = FMath::Max(MaxChannelDifference, PixelDifference);
			if (PixelDifference > ChannelTolerance)
			{
				++OffendingPixels;
			}
		}

		const int32 AllowedOffenders = Pixels[0].Num() / 1000; // 0.1%
		AddInfo(FString::Printf(
			TEXT("M_Test_Toon round-trip parity: %d/%d pixels beyond tolerance %d, max channel difference %d."),
			OffendingPixels, Pixels[0].Num(), ChannelTolerance, MaxChannelDifference));
		TestTrue(
			FString::Printf(
				TEXT("Round-trip twin renders identically to the original (%d of %d pixels beyond tolerance %d, max channel difference %d)."),
				OffendingPixels, Pixels[0].Num(), ChannelTolerance, MaxChannelDifference),
			OffendingPixels <= AllowedOffenders);
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDecompileRenamedChannelUsesMaskTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Roundtrip.RenamedChannelUsesMask",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Regression guard for the renamed-channel swizzle fix. A texture sample lets the author RELABEL its
// per-channel outputs (ChannelNames), but channel selection at compile/render time is driven SOLELY by
// the mask bits (FExpressionInput::Compile applies the connected output's mask; ApplyChannelNames only
// rewrites the cosmetic name). So a green-masked output relabeled with the swizzle letter "R" must
// decompile to ".g" (the mask), NOT ".r" (the misleading label) -- otherwise the regenerated material
// silently samples the wrong channel of a packed MRA/ORM texture. The M_Test_Toon happy path can't catch
// this because its relabel ("M") is not a valid swizzle letter and already falls through to the mask.
bool FDreamShaderDecompileRenamedChannelUsesMaskTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
	if (!TestNotNull(TEXT("Transient probe material created."), Material))
	{
		return false;
	}

	UMaterialExpressionTextureSampleParameter2D* Tex = Cast<UMaterialExpressionTextureSampleParameter2D>(
		UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureSampleParameter2D::StaticClass()));
	if (!TestNotNull(TEXT("Texture sample parameter created."), Tex))
	{
		return false;
	}
	Tex->ParameterName = TEXT("T_MaskProbe");
	Tex->Texture = LoadObject<UTexture>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture"));

	// Relabel with swizzle letters that DISAGREE with the physical masks: the red-masked output becomes
	// "Rd" and the GREEN-masked output becomes "R". If the decompiler trusted the label it would emit
	// ".r" (red) for the green channel; the mask is authoritative, so it must emit ".g".
	Tex->ChannelNames.R = FText::FromString(TEXT("Rd"));
	Tex->ChannelNames.G = FText::FromString(TEXT("R"));
	Tex->ApplyChannelNames();

	// Connect emissive to the output now labelled "R" -- the green-masked one (output index 2).
	if (!TestTrue(TEXT("Connected the relabeled green output to EmissiveColor."),
		UMaterialEditingLibrary::ConnectMaterialProperty(Tex, TEXT("R"), MP_EmissiveColor)))
	{
		return false;
	}

	FString DecompiledSource;
	FString DecompileError;
	if (!TestTrue(
		FString::Printf(TEXT("Renamed-channel probe material decompiles: %s"), *DecompileError),
		GetGraphDecompiler().DecompileMaterial(Material, TEXT("DreamShaderTests/Automation/M_RenamedChannelProbe"), DecompiledSource, DecompileError)))
	{
		return false;
	}

	// The green mask is authoritative, so the emissive must read the GREEN channel regardless of the "R" label.
	TestTrue(TEXT("Relabeled green channel decompiles to the mask-derived '.g' swizzle."),
		DecompiledSource.Contains(TEXT("T_MaskProbe.g")));
	TestFalse(TEXT("Relabeled green channel does NOT decompile to the misleading '.r' label."),
		DecompiledSource.Contains(TEXT("T_MaskProbe.r")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomTextureTest,
	"DreamShader.Compiler.Generate.ThinCustomTexture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 2: texture parameters and state-read builtins reach ThinCustom as REAL nodes through the
// shared Graph construction -- no .ush lowering, no instance-side texture index space, no dummy
// interpolator chunks. The engine enumerates the base's texture parameter natively, which is what
// makes the MI editor and the cook's used-texture gather work with zero instance machinery.
bool FDreamShaderGenerateThinCustomTextureTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustomTexture"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        TextureObjectParameter BaseMap = "/Engine/EngineResources/DefaultTexture";
        ScalarParameter Intensity = 1.0;
    }

    Settings = {
        Backend = "ThinCustom";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float2 uv = UE.TexCoord(Index=0);
        float4 texel = SampleTexture2D(BaseMap, uv);
        Color = texel.rgb * Intensity;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom texture generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("ThinCustom texture instance exists in memory."), Instance))
	{
		return false;
	}

	// The Instance-backend model stays empty: no lowered .ush, no per-instance texture index space,
	// no dummy TexCoord side-effect inputs.

	// Native parameter enumeration through the base's real nodes -- the engine, not synthesized
	// cached data, resolves these.
	UTexture* BaseMapValue = nullptr;
	TestTrue(TEXT("BaseMap texture parameter resolves natively through the chain."),
		Instance->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseMap")), BaseMapValue) && BaseMapValue != nullptr);
	float IntensityValue = 0.0f;
	TestTrue(TEXT("Intensity scalar parameter resolves natively through the chain."),
		Instance->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")), IntensityValue) && FMath::IsNearlyEqual(IntensityValue, 1.0f));

	// The base carries the real nodes: a texture-object parameter and a real TexCoord node (the
	// stock translator allocates the interpolator from the node -- no dummy-chunk ceiling).
	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestTrue(TEXT("Base has a real texture-object-parameter node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionTextureObjectParameter")) >= 1);
		TestTrue(TEXT("Base has a real TextureCoordinate node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionTextureCoordinate")) >= 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomUITest,
	"DreamShader.Compiler.Generate.ThinCustomUI",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 3: the UI domain through ThinCustom. Unlike the Instance backend (which needs a dedicated
// graphless per-domain host asset), the shared Graph construction sets MaterialDomain directly on
// the per-material hidden base -- no host infrastructure at all.
bool FDreamShaderGenerateThinCustomUITest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustomUI"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        VectorParameter BaseTint = float4(0.15, 0.55, 0.95, 1.0);
        ScalarParameter Opacity = 1.0;
    }

    Settings = {
        Backend = "ThinCustom";
        Domain = "UI";
    }

    Outputs = {
        vec3 Color;
        float A;
        Base.EmissiveColor = Color;
        Base.Opacity = A;
    }

    Graph = {
        float2 uv = UE.TexCoord(Index=0);
        float grad = lerp(0.85, 1.0, uv.y);
        Color = BaseTint.rgb * grad;
        A = Opacity;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom UI generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("ThinCustom UI instance exists in memory."), Instance))
	{
		return false;
	}

	FLinearColor BaseTintValue = FLinearColor::Black;
	TestTrue(TEXT("BaseTint vector parameter resolves natively through the chain."),
		Instance->GetVectorParameterValue(FMaterialParameterInfo(TEXT("BaseTint")), BaseTintValue));

	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestEqual(TEXT("The base carries the UI material domain."), Base->MaterialDomain, MD_UI);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomPostProcessTest,
	"DreamShader.Compiler.Generate.ThinCustomPostProcess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 3: the PostProcess domain through ThinCustom. The scene read becomes a REAL
// UMaterialExpressionSceneTexture node on the hidden base -- replacing the Instance backend's named
// value-input machinery (FDreamShaderSceneRead / SceneTextureLookup chunks) for this path.
bool FDreamShaderGenerateThinCustomPostProcessTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustomPP"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        ScalarParameter Saturation = 1.4;
    }

    Settings = {
        Backend = "ThinCustom";
        Domain = "PostProcess";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float3 scene = UE.SceneTexture(Id="PostProcessInput0").rgb;
        float luma = dot(scene, float3(0.299, 0.587, 0.114));
        Color = lerp(float3(luma, luma, luma), scene, Saturation);
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom PostProcess generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("ThinCustom PostProcess instance exists in memory."), Instance))
	{
		return false;
	}

	// No named value-input scene reads: the scene texture is a real node on the base, not a
	// translator-injected chunk on the instance.

	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestEqual(TEXT("The base carries the PostProcess material domain."), Base->MaterialDomain, MD_PostProcess);
		TestTrue(TEXT("The base carries a real SceneTexture node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionSceneTexture")) >= 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomSceneReadsTest,
	"DreamShader.Compiler.Generate.ThinCustomSceneReads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 4: translucent scene reads through ThinCustom. UE.SceneDepth/UE.SceneColor/UE.PixelDepth
// become REAL nodes on the hidden base -- replacing the Instance backend's named value-input
// machinery (FDreamShaderSceneRead + SceneDepth/SceneColor compiler chunks) for this path. The
// engine's own "only translucent materials can read scene color" validation stands in for the
// Instance backend's hand-written pre-flight gate.
bool FDreamShaderGenerateThinCustomSceneReadsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustomSceneReads"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        ScalarParameter FadeDistance = 64.0;
        VectorParameter TintColor = float4(0.3, 0.7, 1.0, 1.0);
    }

    Settings = {
        Backend = "ThinCustom";
        ShadingModel = "Unlit";
        BlendMode = "Translucent";
    }

    Outputs = {
        vec3 Color;
        float Alpha;
        Base.EmissiveColor = Color;
        Base.Opacity = Alpha;
    }

    Graph = {
        float sceneDepth = UE.SceneDepth();
        float pixelDepth = UE.PixelDepth();
        float fade = saturate((sceneDepth - pixelDepth) / FadeDistance);

        float4 behind = UE.SceneColor();
        Color = lerp(behind.rgb, TintColor.rgb, 0.35);
        Alpha = fade;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom scene-reads generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("ThinCustom scene-reads instance exists in memory."), Instance))
	{
		return false;
	}

	// The named value-input machinery stays entirely unused on this path.

	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestEqual(TEXT("The base carries the translucent blend mode."), Base->BlendMode, BLEND_Translucent);
		TestTrue(TEXT("The base carries a real SceneDepth node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionSceneDepth")) >= 1);
		TestTrue(TEXT("The base carries a real SceneColor node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionSceneColor")) >= 1);
		TestTrue(TEXT("The base carries a real PixelDepth node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionPixelDepth")) >= 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateThinCustomMaterialAttributesTest,
	"DreamShader.Compiler.Generate.ThinCustomMaterialAttributes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 5: a whole-MaterialAttributes bind through ThinCustom. The shared Graph construction seeds a
// real MakeMaterialAttributes node and flips bUseMaterialAttributes on the hidden base -- replacing
// the Instance backend's per-channel flattening (the __Attrs_Field local rewrite) for this path.
bool FDreamShaderGenerateThinCustomMaterialAttributesTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoThinCustomMatAttrs"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        VectorParameter Tint = float4(0.6, 0.8, 1.0, 1.0);
        ScalarParameter Rough = 0.35;
        ScalarParameter Metal = 0.0;
    }

    Settings = {
        Backend = "ThinCustom";
        ShadingModel = "DefaultLit";
        BlendMode = "Opaque";
    }

    Outputs = {
        MaterialAttributes Attrs;
        Base.MaterialAttributes = Attrs;
    }

    Graph = {
        Attrs.BaseColor = Tint.rgb;
        Attrs.Roughness = Rough;
        Attrs.Metallic = Metal;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("ThinCustom MaterialAttributes generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("ThinCustom MaterialAttributes instance exists in memory."), Instance))
	{
		return false;
	}


	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestTrue(TEXT("The base routes the surface through MaterialAttributes."), Base->bUseMaterialAttributes);
		TestTrue(TEXT("The base carries a real MakeMaterialAttributes node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionMakeMaterialAttributes")) >= 1);
		TestTrue(TEXT("The base carries the DefaultLit shading model."),
			Base->GetShadingModels().HasShadingModel(MSM_DefaultLit));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateInstanceBackendStateReadsTest,
	"DreamShader.Compiler.Generate.InstanceAliasStateReads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 6: the no-arg state-read wave through the Instance alias. Every name the Instance .ush
// lowering accepted is registered in the node-graph evaluator's UE.* table, so the same source
// produces real nodes on the hidden base (semantics pinned against the DS_ macros).
bool FDreamShaderGenerateInstanceBackendStateReadsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoInstanceStateReads"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Settings = {
        Backend = "Instance";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        float3 wp = UE.WorldPosition();
        float3 op = UE.ObjectPosition();
        float3 refl = UE.ReflectionVector();
        float2 vp = UE.ScreenPosition();
        float rnd = UE.PerInstanceRandom();
        Color = frac(wp * 0.001) * 0.5 + refl * 0.25 + float3(vp * rnd, op.z * 0.0);
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("State-read alias generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("State-read alias material exists in memory."), Instance))
	{
		return false;
	}


	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestTrue(TEXT("UE.WorldPosition is a real node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionWorldPosition")) >= 1);
		TestTrue(TEXT("UE.ObjectPosition is a real node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionObjectPositionWS")) >= 1);
		TestTrue(TEXT("UE.ReflectionVector is a real node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionReflectionVectorWS")) >= 1);
		TestTrue(TEXT("UE.ScreenPosition is a real node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionScreenPosition")) >= 1);
		TestTrue(TEXT("UE.PerInstanceRandom is a real node."),
			CountMaterialExpressionsOfClassName(Base, TEXT("MaterialExpressionPerInstanceRandom")) >= 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateInstanceBackendImportedFunctionTest,
	"DreamShader.Compiler.Generate.InstanceAliasImportedFunction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 6: an out-param imported function through the Instance alias. The shared Graph construction
// materializes the import through its own function-call machinery (same as the Graph backend's
// .dsf/.dsh imports), so the out-param call form keeps working with no .ush call-site rewriting.
bool FDreamShaderGenerateInstanceBackendImportedFunctionTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoInstanceImport"));
	const FString HeaderFileName = AssetName + TEXT("_Shared.dsh");
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString HeaderFilePath;
	if (!WriteAutomationSourceFile(*this, HeaderFileName, MakeSharedHeaderSource(), HeaderFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(HeaderFilePath);

	const FString Source = FString::Printf(TEXT(R"(import "%s";

Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        VectorParameter InColor = (0.5, 0.5, 0.5, 1.0);
        VectorParameter InTint = (1.0, 0.8, 0.6, 1.0);
    }

    Settings = { Backend = "Instance"; ShadingModel = "Unlit"; }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        ApplyAutomationTint(InColor.rgb, InTint.rgb, Color);
    }
}
)"), *HeaderFileName, *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("Imported-function alias generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Imported-function alias material exists in memory."), Instance))
	{
		return false;
	}

	FLinearColor InColorValue = FLinearColor::Black;
	TestTrue(TEXT("InColor resolves natively through the chain."),
		Instance->GetVectorParameterValue(FMaterialParameterInfo(TEXT("InColor")), InColorValue));
	TestNotNull(TEXT("Instance is parented to the hidden base."), Cast<UMaterial>(Instance->Parent.Get()));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGenerateInstanceBackendBaseOverridesTest,
	"DreamShader.Compiler.Generate.InstanceAliasBaseOverrides",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stage 6: long-tail material settings through the Instance alias. They land as plain UMaterial
// properties on the hidden base via the shared reflected settings applier -- the
// FMaterialInstanceBasePropertyOverrides route (and its bOverride_ bookkeeping) is retired with the
// legacy backend.
bool FDreamShaderGenerateInstanceBackendBaseOverridesTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoInstanceOverrides"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Settings = {
        Backend = "Instance";
        ShadingModel = "Unlit";
        BlendMode = "Masked";
        TwoSided = true;
        OpacityMaskClipValue = 0.7;
    }

    Outputs = {
        vec3 Color;
        float Mask;
        Base.EmissiveColor = Color;
        Base.OpacityMask = Mask;
    }

    Graph = {
        Color = vec3(1.0, 1.0, 1.0);
        Mask = 1.0;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	const bool bGenerated = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true, /*bEphemeralThinCustom*/ true);
	if (!TestTrue(FString::Printf(TEXT("Base-overrides alias generation succeeds: %s"), *Message), bGenerated))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Base-overrides alias material exists in memory."), Instance))
	{
		return false;
	}

	UMaterial* Base = Cast<UMaterial>(Instance->Parent.Get());
	if (TestNotNull(TEXT("Instance is parented to the hidden base."), Base))
	{
		TestEqual(TEXT("BlendMode lands on the base."), Base->BlendMode, BLEND_Masked);
		TestTrue(TEXT("TwoSided lands on the base."), Base->TwoSided != 0);
		TestTrue(TEXT("OpacityMaskClipValue lands on the base."), FMath::IsNearlyEqual(Base->OpacityMaskClipValue, 0.7f));
	}

	// The legacy per-instance override route stays untouched: settings live on the base, inherited.
	TestFalse(TEXT("No BlendMode base-property override on the instance."), Instance->BasePropertyOverrides.bOverride_BlendMode != 0);
	TestFalse(TEXT("No ShadingModel base-property override on the instance."), Instance->BasePropertyOverrides.bOverride_ShadingModel != 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderSourceRootImportIsolationTest,
	"DreamShader.Compiler.Imports.SourceRootIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Locks in the rule the source-root design rests on: an unqualified import never leaves its own
// root, and the only way across is the explicit `<root>:<path>` form. A regression here would not
// fail any other test -- it would just quietly let one root shadow another.
bool FDreamShaderSourceRootImportIsolationTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// The DreamShader plugin ships no DreamSource/Shader folder, so creating one here manufactures a second
	// source root without depending on whatever plugins this project happens to have.
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("DreamShader"));
	if (!TestTrue(TEXT("DreamShader plugin is discoverable."), Plugin.IsValid()))
	{
		return false;
	}

	const FString PluginRootDirectory = UE::DreamShader::NormalizeSourceFilePath(
		FPaths::Combine(Plugin->GetBaseDir(), UE::DreamShader::PluginSourceDirectory));
	const bool bPluginRootPreexisted = IFileManager::Get().DirectoryExists(*PluginRootDirectory);

	const FString Probe = TEXT("Namespace(Name = \"RootIsolationProbe\") { Function Pass(in float a, out float b) { b = a; } }\n");
	const FString RelativeProbeName = FString::Printf(TEXT("RootIsolation/%s.dsh"), *MakeUniqueTestAssetName(TEXT("Probe")));

	FString ProjectProbePath;
	if (!WriteAutomationSourceFile(*this, RelativeProbeName, Probe, ProjectProbePath))
	{
		return false;
	}

	const FString PluginProbePath = UE::DreamShader::NormalizeSourceFilePath(
		FPaths::Combine(PluginRootDirectory, RelativeProbeName));
	const FString PluginImporterPath = UE::DreamShader::NormalizeSourceFilePath(
		FPaths::Combine(PluginRootDirectory, TEXT("RootIsolation"), TEXT("Importer.dsm")));

	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PluginProbePath), true);
	const bool bWrotePluginProbe =
		FFileHelper::SaveStringToFile(Probe, *PluginProbePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		&& FFileHelper::SaveStringToFile(Probe, *PluginImporterPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	// The root list is cached; the folder created above is invisible until it is dropped.
	UE::DreamShader::RefreshSourceShaderRoots();

	if (TestTrue(TEXT("Plugin probe files were written."), bWrotePluginProbe))
	{
		// The same source can be recorded before a plugin changes layout or installation.
		const FString OldStamp = TEXT("Plugins/DreamShader/DShader/") + RelativeProbeName;
		TestEqual(TEXT("A legacy plugin stamp follows the discovered root"), ResolveStampedSourcePath(OldStamp), PluginProbePath);
		TestEqual(TEXT("An explicit project token works too"), ResolveStampedSourcePath(TEXT("Project:") + OldStamp), PluginProbePath);
		const FString OldInstall = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Plugins") /
			TEXT("DreamShader") / TEXT("DreamSource/Shader") / RelativeProbeName);
		TestEqual(TEXT("A moved plugin keeps its source link"), ResolveStampedSourcePath(OldInstall), PluginProbePath);
		TestNotEqual(TEXT("A similar name cannot claim the source"),
			ResolveStampedSourcePath(TEXT("Plugins/OtherDreamShader/DShader/") + RelativeProbeName), PluginProbePath);
		TestFalse(TEXT("An executable-relative path is not a portable stamp"), IsPortableSourceStamp(TEXT("../../../Old.dss")));
		TestEqual(TEXT("a category before the owner is allowed"),
			ResolveStampedSourcePath(TEXT("Plugins\\Marketplace\\DreamShader\\DShader\\") + RelativeProbeName), PluginProbePath);
		for (const TCHAR* Prefix : { TEXT("Plugins/Missing/DShader/"), TEXT("Plugins/Missing/DreamSource/Shader/"),
			TEXT("Plugins/DreamShader/DShader/"), TEXT("Plugins/DreamShader/DreamSource/Shader/") })
		{
			for (const TCHAR* Inner : { TEXT("DreamShader/DShader/"), TEXT("DreamShader/DreamSource/Shader/") })
			{
				const FString Nested = FString(Prefix) + Inner + RelativeProbeName;
				TestEqual(TEXT("an inner folder cannot claim or shorten a missing path"),
					ResolveStampedSourcePath(Nested), UE::DreamShader::NormalizeSourceFilePath(FPaths::ProjectDir() / Nested));
			}
		}
		TestNotEqual(TEXT("the relative part cannot switch roots"),
			ResolveStampedSourcePath(TEXT("Plugins/Other/DShader/../DreamShader/DShader/") + RelativeProbeName), PluginProbePath);
		const FString Existing = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("DreamShaderTests") /
			TEXT("Plugins/DreamShader/DShader") / RelativeProbeName);
		if (TestFalse(TEXT("the unique historical location starts empty"), FPaths::FileExists(Existing))
			&& TestTrue(TEXT("create a second copy at its historical location"), FFileHelper::SaveStringToFile(Probe, *Existing)))
		{
			TestEqual(TEXT("an existing original wins"), ResolveStampedSourcePath(Existing), UE::DreamShader::NormalizeSourceFilePath(Existing));
			IFileManager::Get().Delete(*Existing);
		}

		// The project probe's path *relative to the project root*, which is exactly the specifier a
		// plugin file would have to write if roots fell back to one another.
		FString ProjectRelativeSpecifier = ProjectProbePath;
		FPaths::MakePathRelativeTo(ProjectRelativeSpecifier, *(UE::DreamShader::GetSourceShaderDirectory() + TEXT("/")));

		FString Resolved;
		FString Error;

		TestFalse(
			TEXT("An unqualified specifier does not reach the project root from a plugin root."),
			FDreamShaderDependencyGraphService::ResolveImportPath(PluginImporterPath, ProjectRelativeSpecifier, Resolved, &Error));
		TestTrue(
			TEXT("An ordinary miss carries no root-specific error."),
			Error.IsEmpty());

		Resolved.Reset();
		TestTrue(
			TEXT("A Project: qualified specifier does reach the project root."),
			FDreamShaderDependencyGraphService::ResolveImportPath(
				PluginImporterPath,
				FString::Printf(TEXT("Project:%s"), *ProjectRelativeSpecifier),
				Resolved,
				&Error));
		TestEqual(TEXT("It resolves to the project probe."), Resolved, ProjectProbePath);

		Resolved.Reset();
		TestTrue(
			TEXT("A Plugin.<Name>: qualified specifier reaches that plugin's root from the project."),
			FDreamShaderDependencyGraphService::ResolveImportPath(
				ProjectProbePath,
				FString::Printf(TEXT("Plugin.DreamShader:%s"), *RelativeProbeName),
				Resolved,
				&Error));
		TestEqual(TEXT("It resolves to the plugin probe."), Resolved, PluginProbePath);

		Resolved.Reset();
		Error.Reset();
		TestFalse(
			TEXT("A qualifier naming no live root fails."),
			FDreamShaderDependencyGraphService::ResolveImportPath(
				ProjectProbePath,
				TEXT("Plugin.NotInstalled:Whatever.dsh"),
				Resolved,
				&Error));
		TestTrue(
			TEXT("...with the dedicated diagnostic."),
			Error.Contains(TEXT("is not a DreamShader source root")));

		// A Windows drive letter must not be mistaken for a qualifier, or an absolute path would stop
		// reporting the plain unresolved-import error it always reported.
		Resolved.Reset();
		Error.Reset();
		TestFalse(
			TEXT("An absolute path is not read as a root qualifier."),
			FDreamShaderDependencyGraphService::ResolveImportPath(ProjectProbePath, TEXT("C:/Nowhere/Probe.dsh"), Resolved, &Error));
		TestTrue(
			TEXT("...and reports no root-specific error."),
			Error.IsEmpty());
	}

	DeleteSourceFileForAutomation(ProjectProbePath);
	DeleteSourceFileForAutomation(PluginProbePath);
	DeleteSourceFileForAutomation(PluginImporterPath);
	IFileManager::Get().DeleteDirectory(*FPaths::GetPath(PluginProbePath), false, true);
	if (!bPluginRootPreexisted)
	{
		IFileManager::Get().DeleteDirectory(*PluginRootDirectory, false, true);
	}
	UE::DreamShader::RefreshSourceShaderRoots();

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderSourceFolderTest,
	"DreamShader.Sources.MirrorFolderOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderSourceFolderTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private::Tests;
	namespace Compiler = ::UE::DreamShader::Editor::Compiler;
	FDreamShaderCompile2Fixture Fixture(TEXT("Paths/Water"), TEXT("Automation"));
	const FString Folder = Fixture.GetPackagePath();
	const FString Relative = Folder.RightChop(6); // remove /Game/
	const FString Body = TEXT("export void M_Water(inout material m) { m.EmissiveColor = float3(1, 0, 0); }\n");

	auto CheckPath = [&](const FString& Name, const FString& Expected)
	{
		const FString Directive = Name.IsEmpty() ? FString() : TEXT("/// @name ") + Name + TEXT("\n");
		if (!Fixture.WriteSource(*this, Directive + Body))
		{
			return;
		}
		Compiler::FDreamShaderProductResolution Result;
		if (TestTrue(TEXT("Resolve material"), Compiler::ResolveDreamShaderSourceProducts(Fixture.GetSourceFilePath(), Result))
			&& TestEqual(TEXT("One export"), Result.Products.Num(), 1))
		{
			TestEqual(*FString::Printf(TEXT("Package for @name '%s'"), *Name), Result.Products[0].PackageName, Expected);
		}
	};
	CheckPath(TEXT(""), Folder / TEXT("M_Water"));
	CheckPath(TEXT("M_Lake"), Folder / TEXT("M_Lake"));
	CheckPath(Relative / TEXT("M_Lake"), Folder / TEXT("M_Lake"));
	CheckPath(Relative + TEXT("Extra/M_Lake"), Folder / (Relative + TEXT("Extra/M_Lake")));
	CheckPath(TEXT("/Game/Other/M_Lake"), TEXT("/Game/Other/M_Lake"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDestinationOwnerTest,
	"DreamShader.Sources.ProtectLiveDestinationOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDestinationOwnerTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;
	FScopedDreamShaderGraphBackendPin BackendPin;
	AddExpectedAutomationCleanupWarnings(*this);
	for (bool bQualifiedFirst : { false, true })
	{
		FDreamShaderCompile2Fixture Fixture(MakeUniqueTestAssetName(TEXT("Owner")), TEXT("Automation"));
		const FString ObjectPath = Fixture.MakeObjectPath(TEXT("M_Water"));
		AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
		const FString Bare = TEXT("export void M_Water(inout material m) { m.EmissiveColor = float3(1,0,0); }\n");
		const FString Qualified = TEXT("/// @name ") + Fixture.MakeLegacyAssetName(TEXT("M_Water"))
			+ TEXT("\nexport void Other(inout material m) { m.EmissiveColor = float3(0,1,0); }\n");
		FString OtherPath;
		if (!Fixture.WriteSource(*this, Bare) || !Fixture.WriteSiblingSource(*this, TEXT("Other.dss"), Qualified, OtherPath))
		{
			return false;
		}
		const FString& First = bQualifiedFirst ? OtherPath : Fixture.GetSourceFilePath();
		const FString& Second = bQualifiedFirst ? Fixture.GetSourceFilePath() : OtherPath;
		UE::DreamShader::FDreamShaderError Error;
		if (!TestTrue(TEXT("the first source builds"), CompileDreamShaderTestAssets(First, Error, true)))
		{
			AddInfo(Error.Message);
			return false;
		}
		Fixture.TrackObjectPath(ObjectPath);
		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		if (!TestNotNull(TEXT("the first graph exists"), Material)) { return false; }
		const FString Stamp = GetGeneratedAssetSourceFile(Material);
		const FString Digest = GetOutputDigestMetadata(Material);
		for (bool bForce : { false, true })
		{
			TestFalse(TEXT("a second live source cannot claim this graph"), CompileDreamShaderTestAssets(Second, Error, bForce));
			TestEqual(TEXT("the refusal identifies a source collision"), Error.Code, FString(TEXT("DSH8280")));
			TestEqual(TEXT("the original stamp survives"), GetGeneratedAssetSourceFile(Material), Stamp);
			TestEqual(TEXT("the graph digest survives"), GetOutputDigestMetadata(Material), Digest);
			TestTrue(TEXT("the graph still matches the digest"), ClassifyGeneratedAsset(Material) == EDreamShaderDigestState::Generated);
		}
		if (!TestTrue(TEXT("remove the old fixture source"), IFileManager::Get().Delete(*First))) { return false; }
		TestTrue(TEXT("a moved source may take over"), CompileDreamShaderTestAssets(Second, Error, false));
		TestEqual(TEXT("new owner recorded"), GetGeneratedAssetSourceFile(Material), MakeProjectRelativeSourcePath(Second));
	}

	FDreamShaderCompile2Fixture Pair(MakeUniqueTestAssetName(TEXT("Alias")), TEXT("Automation"));
	const FString Aliases = TEXT("export float MF_Wave(float x) { return x; }\n/// @name ")
		+ Pair.MakeLegacyAssetName(TEXT("MF_Wave")) + TEXT("\nexport float Other(float x) { return x * 2.0; }\n");
	if (!Pair.WriteSource(*this, Aliases)) { return false; }
	UE::DreamShader::FDreamShaderError Error;
	TestFalse(TEXT("same-file aliases are refused"), CompileDreamShaderTestAssets(Pair.GetSourceFilePath(), Error, true));
	TestEqual(TEXT("the duplicate export diagnostic"), Error.Code, FString(TEXT("DSH8281")));
	TestFalse(TEXT("neither export wrote a package"), FPackageName::DoesPackageExist(Pair.GetPackagePath() / TEXT("MF_Wave")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderProjectContentPluginScopeTest,
	"DreamShader.Sources.ProjectContentPluginScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Locks in the rule the cook's failure policy rests on. A source under an engine or marketplace plugin
// belongs to that plugin: gate 3 refuses to generate into its mount (DSH8090), and the project may not
// edit the file either, so a failure there must not abort a host project's cook -- those assets ship
// with that plugin. Everything below reads the live plugin list, so the test holds in whatever project
// it runs in.
bool FDreamShaderProjectContentPluginScopeTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;

	const FString ProjectPluginsDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectPluginsDir());

	int32 ProjectPluginCount = 0;
	for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
	{
		const bool bUnderProjectPlugins = FPaths::IsUnderDirectory(
			FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir()),
			ProjectPluginsDirectory);
		const bool bProjectPlugin = Plugin->GetType() == EPluginType::Project && bUnderProjectPlugins;

		const FString What = FString::Printf(TEXT("'%s' is a plugin this project generates into."), *Plugin->GetName());
		if (bProjectPlugin)
		{
			TestTrue(What, IsProjectContentPlugin(*Plugin));
			++ProjectPluginCount;
		}
		else
		{
			TestFalse(What, IsProjectContentPlugin(*Plugin));
		}
	}

	TestTrue(TEXT("The project has at least one plugin of its own."), ProjectPluginCount > 0);

	// A concrete engine plugin, and one DreamShader itself depends on.
	if (const TSharedPtr<IPlugin> EnginePlugin = IPluginManager::Get().FindPlugin(TEXT("WebSocketNetworking")))
	{
		TestFalse(TEXT("An engine plugin is not a plugin this project generates into."), IsProjectContentPlugin(*EnginePlugin));
	}

	// Every discovered root carries that answer: it is what the cook reads for a source that failed.
	for (const FDreamShaderSourceRoot& Root : GetSourceShaderRoots())
	{
		if (Root.PluginName.IsEmpty())
		{
			TestTrue(TEXT("The project root is the project's own."), Root.bIsProjectRoot);
			continue;
		}

		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Root.PluginName);
		const FString Discoverable = FString::Printf(TEXT("Root '%s' names a discoverable plugin."), *Root.DisplayName);
		if (!TestTrue(Discoverable, Plugin.IsValid()))
		{
			continue;
		}

		const FString What = FString::Printf(TEXT("Root '%s' carries the project-plugin answer."), *Root.DisplayName);
		if (IsProjectContentPlugin(*Plugin))
		{
			TestTrue(What, Root.bIsProjectPlugin);
		}
		else
		{
			TestFalse(What, Root.bIsProjectPlugin);
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderGraphLayoutNoOverlapTest,
	FDreamShaderQuietAutomationTestBase,
	"DreamShader.Gen.Layout.NoOverlap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderGraphLayoutNoOverlapTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	// Layout places a UMaterial graph, so pin the Graph backend rather than letting this route to a
	// hidden ThinCustom base that the object path would not resolve to.
	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_Layout"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	// Four connected outputs, so the pass builds several blocks; one subexpression every output
	// shares, so blocks bridge through DS_Shared_* reroutes; and edges spanning more than one rank.
	//
	// Two things make the overlap assertion mean anything. Balanced trees, because rank is distance
	// to the sink and a plain chain would put exactly one node in every column, with nothing ever
	// stacked to collide. And the pair of Blend8 call sites, because ordinary math nodes are short:
	// UMaterialExpression defaults bCollapsed to true, so an Add draws no preview and stands about
	// 124 tall, which any plausible fixed row pitch clears. A Function call site becomes a
	// UMaterialExpressionCustom with one pin per argument -- eight of them here, about 292 tall --
	// and the two sit at the same rank, which is the shape that actually collided.
	const FString Source = FString::Printf(TEXT(R"(
Function float Blend8(in float a, in float b, in float c, in float d, in float e, in float f, in float g, in float h)
{
    return a * 0.2 + b * 0.15 + c * 0.15 + d * 0.1 + e * 0.1 + f * 0.1 + g * 0.1 + h * 0.1;
}

Shader(Name="DreamShaderTests/Automation/%s")
{
    Properties = {
        ScalarParameter A = 0.25;
        ScalarParameter B = 0.5;
        VectorParameter Tint = float4(1.0, 0.5, 0.25, 1.0);
    }

    Settings = {
        Domain = "Surface";
        ShadingModel = "DefaultLit";
    }

    Outputs = {
        float3 BaseColor;
        float  Metallic;
        float  Roughness;
        float3 Emissive;
        Base.BaseColor     = BaseColor;
        Base.Metallic      = Metallic;
        Base.Roughness     = Roughness;
        Base.EmissiveColor = Emissive;
    }

    Graph = {
        float2 uv = UE.TexCoord(Index=0);
        float Common = A * B + uv.x;

        float t0 = Common * 0.5 + A;
        float t1 = Common * 1.5 + B;
        float t2 = Common * 2.5 + A;
        float t3 = Common * 3.5 + B;
        float u0 = t0 + t1;
        float u1 = t2 + t3;
        float v0 = u0 + u1;

        float p = Blend8(A, B, uv.x, uv.y, v0, A + B, A * 2.0, B * 2.0);
        float q = Blend8(B, A, uv.y, uv.x, v0, A - B, A * 3.0, B * 3.0);
        float r = p + q;

        BaseColor = Tint.rgb * r;
        Metallic  = u0 * 0.5;
        Roughness = u1 * 0.25;
        Emissive  = Tint.rgb * p;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	// The promises below are every style's. Blocks is what a project gets unless it says otherwise; Classic, the 1.x
	// layout, is the one the overlap was found in. Each builds the same source over again, by force.
	struct FStyleCase
	{
		EDreamShaderGraphLayoutStyle Style;
		const TCHAR* Name;
	};
	static const FStyleCase StyleCases[] = {
		{ EDreamShaderGraphLayoutStyle::Blocks, TEXT("Blocks") },
		{ EDreamShaderGraphLayoutStyle::Classic, TEXT("Classic") },
	};
	for (const FStyleCase& Case : StyleCases)
	{
		FScopedDreamShaderLayoutStylePin StylePin(Case.Style);

		FString Message;
		if (!TestTrue(
			FString::Printf(TEXT("%s: material generation succeeds: %s"), Case.Name, *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, true)))
		{
			return false;
		}

		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		if (!TestNotNull(*FString::Printf(TEXT("%s: generated material loads"), Case.Name), Material))
		{
			return false;
		}

		struct FPlacedNode
		{
			UMaterialExpression* Expression = nullptr;
			int32 MinX = 0;
			int32 MinY = 0;
			int32 MaxX = 0;
			int32 MaxY = 0;
		};

		TArray<FPlacedNode> PlacedNodes;
		for (auto&& ExpressionPtr : Material->GetExpressions())
		{
			UMaterialExpression* Expression = ExpressionPtr;
			if (!Expression)
			{
				continue;
			}

			// Measured by exactly the rule the placement used, so the assertion below is about where the
			// nodes were put rather than about the estimate itself.
			const FLayoutNodeSize Size = EstimateMaterialNodeSize(Expression);
			FPlacedNode& Placed = PlacedNodes.AddDefaulted_GetRef();
			Placed.Expression = Expression;
			Placed.MinX = Expression->MaterialExpressionEditorX;
			Placed.MinY = Expression->MaterialExpressionEditorY;
			Placed.MaxX = Placed.MinX + Size.Width;
			Placed.MaxY = Placed.MinY + Size.Height;
		}

		if (!TestTrue(*FString::Printf(TEXT("%s: the generated graph has enough nodes to exercise layout."), Case.Name), PlacedNodes.Num() >= 8))
		{
			return false;
		}

		// The regression this guards: spacing used to be a fixed 220 rows / 420 columns against an assumed
		// 320 x 150 footprint. A node carrying an expression preview is already ~248 tall on its own, so
		// column neighbours overlapped each other.
		int32 OverlapCount = 0;
		FString FirstOverlap;
		for (int32 Left = 0; Left < PlacedNodes.Num(); ++Left)
		{
			for (int32 Right = Left + 1; Right < PlacedNodes.Num(); ++Right)
			{
				const FPlacedNode& First = PlacedNodes[Left];
				const FPlacedNode& Second = PlacedNodes[Right];
				const bool bOverlaps = First.MinX < Second.MaxX && Second.MinX < First.MaxX
					&& First.MinY < Second.MaxY && Second.MinY < First.MaxY;
				if (!bOverlaps)
				{
					continue;
				}

				++OverlapCount;
				if (FirstOverlap.IsEmpty())
				{
					FirstOverlap = FString::Printf(
						TEXT("%s (%d,%d)-(%d,%d) vs %s (%d,%d)-(%d,%d)"),
						*First.Expression->GetName(), First.MinX, First.MinY, First.MaxX, First.MaxY,
						*Second.Expression->GetName(), Second.MinX, Second.MinY, Second.MaxX, Second.MaxY);
				}
			}
		}

		TestEqual(
			*FString::Printf(TEXT("%s: no two laid-out nodes overlap (first: %s)"), Case.Name, *FirstOverlap),
			OverlapCount,
			0);

		// Generated boxes carry bGroupMode, so a node poking out of the box it sits in is a node the box
		// will leave behind when it is dragged.
		int32 CommentCount = 0;
		int32 EscapingNodeCount = 0;
		for (auto&& CommentPtr : Material->GetEditorComments())
		{
			UMaterialExpressionComment* Comment = CommentPtr;
			if (!Comment || !Comment->Text.StartsWith(TEXT("DreamShader: ")))
			{
				continue;
			}

			++CommentCount;
			const int32 BoxMinX = Comment->MaterialExpressionEditorX;
			const int32 BoxMinY = Comment->MaterialExpressionEditorY;
			const int32 BoxMaxX = BoxMinX + Comment->SizeX;
			const int32 BoxMaxY = BoxMinY + Comment->SizeY;
			for (const FPlacedNode& Node : PlacedNodes)
			{
				const bool bIntersects = Node.MinX < BoxMaxX && BoxMinX < Node.MaxX
					&& Node.MinY < BoxMaxY && BoxMinY < Node.MaxY;
				const bool bContained = Node.MinX >= BoxMinX && Node.MaxX <= BoxMaxX
					&& Node.MinY >= BoxMinY && Node.MaxY <= BoxMaxY;
				if (bIntersects && !bContained)
				{
					++EscapingNodeCount;
				}
			}
		}

		TestTrue(*FString::Printf(TEXT("%s: layout produced at least one DreamShader comment box."), Case.Name), CommentCount > 0);
		TestEqual(*FString::Printf(TEXT("%s: no node hangs out of the comment box it sits in."), Case.Name), EscapingNodeCount, 0);
	}
	return true;
}


// ---------------------------------------------------------------------------------------------
// Divergence detection: the output digest, and the gate that refuses to rebuild over a hand edit.
//
// Two failure directions matter, and they are not symmetric. A MISSED edit destroys somebody's
// work silently, which is the bug this whole mechanism exists to fix. A FALSE report refuses a
// rebuild that was perfectly safe, which is merely annoying -- but it would be annoying on every
// asset in the project at once, so the "this is not an edit" cases below are load-bearing too.
// ---------------------------------------------------------------------------------------------

namespace UE::DreamShader::Editor::Private::Tests
{
	/** A minimal Graph-backend material whose tint is a caller-chosen literal, so the source hash
	 *  can be moved (which is what makes a rebuild attempt reach the divergence gate at all --
	 *  an unchanged source is skipped long before it). */
	FString MakeDivergenceMaterialSourceNamed(const FString& BlockName, const TCHAR* TintExpression)
	{
		return FString::Printf(TEXT(R"(
Shader(Name="%s")
{
    Properties = {
        vec3 Tint = %s;
    }

    Settings = {
        Backend = "Graph";
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint;
    }
}
)"), *BlockName, TintExpression);
	}

	FString MakeDivergenceMaterialSource(const FString& AssetName, const TCHAR* TintExpression)
	{
		return MakeDivergenceMaterialSourceNamed(FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *AssetName), TintExpression);
	}

	FString MakeDivergenceFunctionSourceNamed(const FString& BlockName, const TCHAR* ScaleExpression)
	{
		return FString::Printf(TEXT(R"(
ShaderFunction(Name="%s")
{
    Inputs = {
        vec3 InColor;
    }

    Outputs = {
        vec3 OutColor;
    }

    Graph = {
        OutColor = (InColor * %s);
    }
}
)"), *BlockName, ScaleExpression);
	}

	FString MakeDivergenceFunctionSource(const FString& AssetName, const TCHAR* ScaleExpression)
	{
		return MakeDivergenceFunctionSourceNamed(FString::Printf(TEXT("DreamShaderTests/Automation/%s"), *AssetName), ScaleExpression);
	}

	/** Report the first line on which two digest texts differ. A bare hash comparison can only say
	 *  "these are not equal", which is useless for the one question that matters when this fails:
	 *  WHICH field is carrying per-generation identity into a fingerprint that must be stable. */
	void ReportFirstDigestDifference(FAutomationTestBase& Test, const FString& Left, const FString& Right)
	{
		TArray<FString> LeftLines;
		TArray<FString> RightLines;
		Left.ParseIntoArrayLines(LeftLines, /*bCullEmpty*/ false);
		Right.ParseIntoArrayLines(RightLines, /*bCullEmpty*/ false);

		const int32 SharedLineCount = FMath::Min(LeftLines.Num(), RightLines.Num());
		for (int32 LineIndex = 0; LineIndex < SharedLineCount; ++LineIndex)
		{
			if (!LeftLines[LineIndex].Equals(RightLines[LineIndex], ESearchCase::CaseSensitive))
			{
				Test.AddError(FString::Printf(
					TEXT("Digest line %d differs:\n  before: %s\n  after : %s"),
					LineIndex,
					*LeftLines[LineIndex],
					*RightLines[LineIndex]));
				return;
			}
		}

		if (LeftLines.Num() != RightLines.Num())
		{
			Test.AddError(FString::Printf(
				TEXT("Digest line count differs: %d before, %d after. First extra line: %s"),
				LeftLines.Num(),
				RightLines.Num(),
				LeftLines.Num() > RightLines.Num() ? *LeftLines[SharedLineCount] : *RightLines[SharedLineCount]));
		}
	}

	/** Generate a Graph-backend material and hand back the loaded asset, or null on failure. */
	UMaterial* GenerateDivergenceTestMaterial(
		FAutomationTestBase& Test,
		FScopedDreamShaderAutomationArtifacts& Artifacts,
		const FString& AssetName,
		const FString& ObjectPath,
		const TCHAR* TintExpression,
		FString& OutSourceFilePath)
	{
		if (!WriteAutomationSourceFile(Test, AssetName + TEXT(".dsm"), MakeDivergenceMaterialSource(AssetName, TintExpression), OutSourceFilePath))
		{
			return nullptr;
		}
		Artifacts.AddSourceFile(OutSourceFilePath);

		FString Message;
		if (!Test.TestTrue(
				FString::Printf(TEXT("Material generation succeeds: %s"), *Message),
				::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(OutSourceFilePath, Message, /*bForce*/ true)))
		{
			return nullptr;
		}

		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		Test.TestNotNull(FString::Printf(TEXT("Generated material loads from '%s'."), *ObjectPath), Material);
		return Material;
	}
}

namespace UE::DreamShader::Editor::Private::Tests
{
	/**
	 * GenerateDivergenceTestMaterial in a scratch package root. The tests that built their Graph material transiently
	 * under 1.x (Atomic.*, Divergence.DetachHandsTheAssetOver, OpenEditor.OpenAssetEditorBlocksRebuild) use this one:
	 * a Graph material always saves in 2.0, and the fixture deletes the source and every asset under its package path.
	 * The source's Name= points at the fixture's package path, so a rebuild of the same asset rewrites Fixture's source.
	 */
	UMaterial* CompileDivergenceFixtureMaterial(
		FAutomationTestBase& Test,
		FDreamShaderCompile2Fixture& Fixture,
		const FString& AssetName,
		const TCHAR* TintExpression)
	{
		const FString ObjectPath = Fixture.MakeObjectPath(AssetName);
		Fixture.TrackObjectPath(ObjectPath);
		AddExpectedNewAssetProbeWarnings(Test, ObjectPath);

		if (!Fixture.WriteSource(Test, MakeDivergenceMaterialSourceNamed(Fixture.MakeLegacyAssetName(AssetName), TintExpression)))
		{
			return nullptr;
		}

		FString Message;
		if (!Test.TestTrue(
				FString::Printf(TEXT("Material compile succeeds: %s"), *Message),
				CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, /*bForce*/ true)))
		{
			return nullptr;
		}

		UMaterial* Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
		Test.TestNotNull(TEXT("The compiled material loads from the fixture's package path."), Material);
		return Material;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceCleanRebuildTest,
	"DreamShader.Compiler.Divergence.CleanRebuildStaysGenerated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The false-positive guard. If a freshly generated asset did not classify as Generated -- or stopped
// doing so after an identical rebuild -- every compile in the project would start reporting a hand
// edit that never happened.
bool FDreamShaderDivergenceCleanRebuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeClean"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	TestEqual(
		TEXT("A freshly generated material classifies as Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	const FString FirstDigest = BuildOutputDigest(Material);
	const FString FirstDigestText = BuildOutputDigestText(Material);
	TestFalse(TEXT("The digest is non-empty for a material"), FirstDigest.IsEmpty());

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("Identical rebuild succeeds: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true)))
	{
		return false;
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Material still loads after the rebuild"), Material))
	{
		return false;
	}

	const FString SecondDigest = BuildOutputDigest(Material);
	if (!TestEqual(TEXT("An identical rebuild reproduces the same digest"), SecondDigest, FirstDigest))
	{
		ReportFirstDigestDifference(*this, FirstDigestText, BuildOutputDigestText(Material));
	}
	TestEqual(
		TEXT("The rebuilt material still classifies as Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceIgnoresCosmeticEditsTest,
	"DreamShader.Compiler.Divergence.CosmeticEditsAreNotDivergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Node positions are reassigned by the layout pass on every rebuild, and a comment box without the
// DreamShader prefix is documented as surviving one. Neither is something a rebuild can destroy, so
// neither may block one.
bool FDreamShaderDivergenceIgnoresCosmeticEditsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeCosmetic"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	if (!TestTrue(TEXT("The generated material has at least one node to move"), Material->GetExpressions().Num() > 0))
	{
		return false;
	}

	for (const TObjectPtr<UMaterialExpression>& Expression : Material->GetExpressions())
	{
		if (Expression)
		{
			Expression->MaterialExpressionEditorX += 137;
			Expression->MaterialExpressionEditorY -= 42;
		}
	}

	TestEqual(
		TEXT("Dragging every node leaves the material Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	UMaterialExpressionComment* Comment = NewObject<UMaterialExpressionComment>(Material, NAME_None, RF_Transactional);
	Comment->Text = TEXT("Reviewed by hand");
	Material->GetExpressionCollection().AddComment(Comment);

	TestEqual(
		TEXT("A user comment box leaves the material Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceDetectsHandEditsTest,
	"DreamShader.Compiler.Divergence.HandEditsAreDetected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The three shapes of edit a rebuild would destroy: a render-state property it resets, a graph
// connection it rewires, and a node it deletes.
bool FDreamShaderDivergenceDetectsHandEditsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeEdit"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	// A property from the reset list.
	Material->TwoSided = true;
	TestEqual(
		TEXT("Ticking Two Sided by hand reads as divergence"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Diverged));
	Material->TwoSided = false;
	TestEqual(
		TEXT("Putting Two Sided back makes the material Generated again"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	// A node added by hand.
	UMaterialExpressionConstant* AddedConstant =
		Cast<UMaterialExpressionConstant>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant::StaticClass()));
	if (!TestNotNull(TEXT("A constant node can be added by hand"), AddedConstant))
	{
		return false;
	}
	AddedConstant->R = 0.75f;
	TestEqual(
		TEXT("Adding a node by hand reads as divergence"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Diverged));

	// A property change on a node the generator made.
	UMaterialEditingLibrary::DeleteMaterialExpression(Material, AddedConstant);
	TestEqual(
		TEXT("Deleting the added node makes the material Generated again"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	for (const TObjectPtr<UMaterialExpression>& Expression : Material->GetExpressions())
	{
		if (UMaterialExpressionVectorParameter* Parameter = Cast<UMaterialExpressionVectorParameter>(Expression))
		{
			Parameter->DefaultValue = FLinearColor(0.0f, 1.0f, 0.0f, 1.0f);
			break;
		}
	}
	TestEqual(
		TEXT("Retuning a generated parameter's default reads as divergence"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Diverged));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceBlocksRebuildTest,
	"DreamShader.Compiler.Divergence.DivergedAssetIsNotRebuilt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The whole point: a source edit that would previously have cleared the graph now comes out as a
// refusal, with the asset byte-for-byte as the user left it. -Force alone is refused as well; only a
// revert-scoped rebuild gets through, because only the Revert action may override a divergence.
bool FDreamShaderDivergenceBlocksRebuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeBlock"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	UMaterialExpressionConstant* AddedConstant =
		Cast<UMaterialExpressionConstant>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant::StaticClass()));
	if (!TestNotNull(TEXT("A constant node can be added by hand"), AddedConstant))
	{
		return false;
	}
	AddedConstant->R = 0.75f;
	const int32 EditedExpressionCount = Material->GetExpressions().Num();

	// Move the source too. Without this the compile is skipped by the source hash and never reaches
	// the gate -- which is correct behaviour, and also why this test would silently prove nothing.
	if (!WriteAutomationSourceFile(
			*this,
			AssetName + TEXT(".dsm"),
			MakeDivergenceMaterialSource(AssetName, TEXT("vec3(0.1, 0.9, 0.4)")),
			SourceFilePath))
	{
		return false;
	}

	FString Message;
	const bool bRebuilt = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ false);
	TestFalse(TEXT("A changed source does NOT rebuild over a hand-edited asset"), bRebuilt);
	TestTrue(
		FString::Printf(TEXT("The refusal explains itself: %s"), *Message),
		Message.Contains(TEXT("edited by hand")));
	TestTrue(
		FString::Printf(TEXT("The refusal names the three ways out: %s"), *Message),
		Message.Contains(TEXT("Revert to Source"))
			&& Message.Contains(TEXT("Adopt Into Source"))
			&& Message.Contains(TEXT("Detach From DreamShader")));

	// The other half of the DSH8115 contract, asserted against a REAL refusal rather than a rebuilt
	// copy of the format string: the editor bridge recovers the asset and the source out of this
	// message to raise the notification (Bridge/DreamShaderDivergenceNotice.h). Reword the message
	// without rewording the anchor and the notification silently stops appearing, with every other
	// assertion in this file still green. AddInfo, not the assertion text: an ObjectPath inside a
	// failure message is swallowed by AddExpectedNewAssetProbeWarnings.
	{
		FDreamShaderDivergenceReport Report;
		AddInfo(FString::Printf(TEXT("Divergence refusal message: %s"), *Message));
		if (TestTrue(TEXT("The refusal parses as a divergence report"), TryParseDivergenceRefusal(Message, Report)))
		{
			TestTrue(TEXT("The parsed report names the refused asset"), Report.AssetPath == ObjectPath);
			TestTrue(TEXT("The parsed report names a source file"), !Report.SourceFilePath.IsEmpty());
		}
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The refused material still exists"), Material))
	{
		return false;
	}
	TestEqual(
		TEXT("The refused rebuild left the graph untouched"),
		Material->GetExpressions().Num(),
		EditedExpressionCount);
	TestEqual(
		TEXT("The refused material is still Diverged"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Diverged));

	// A forced compile is NOT enough on its own -- bForce answers a question about the source hash,
	// and the editor's startup sweep asserts it for every file it touches.
	TestFalse(
		TEXT("Even a forced rebuild does not overwrite a hand-edited asset"),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true));

	// Revert: what the user's confirmation of the Revert dialog reaches the generator as.
	{
		FScopedDreamShaderRevertDiverged RevertScope;
		if (!TestTrue(
				FString::Printf(TEXT("A revert-scoped rebuild goes through: %s"), *Message),
				::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true)))
		{
			return false;
		}
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The reverted material loads"), Material))
	{
		return false;
	}
	TestEqual(
		TEXT("The reverted material classifies as Generated again"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceDetachTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Divergence.DetachHandsTheAssetOver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDivergenceDetachTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("DivergenceDetach"), TEXT("Automation"), TEXT("dsm"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeDetach"));
	UMaterial* Material = CompileDivergenceFixtureMaterial(*this, Fixture, AssetName, TEXT("vec3(1.0, 0.2, 0.2)"));
	if (!Material)
	{
		return false;
	}

	ClearDreamShaderMetadata(Material);
	TestEqual(
		TEXT("A detached asset classifies as Foreign"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Foreign));

	// The ownership guard takes over from here: even a forced rebuild has to leave it alone, because
	// after a detach the asset is indistinguishable from one somebody authored by hand.
	FString Message;
	const bool bRebuilt = CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, /*bForce*/ true);
	TestFalse(TEXT("A forced rebuild does not reclaim a detached asset"), bRebuilt);
	TestTrue(
		FString::Printf(TEXT("The refusal is the ownership guard's: %s"), *Message),
		Message.Contains(TEXT("was not generated by DreamShader")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceFunctionTest,
	"DreamShader.Compiler.Divergence.FunctionHandEditIsDetected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Functions are the case with teeth: an emptied one takes every call site down with it, so the gate
// has to fire before SetMaterialFunctionUsage, not merely before the graph teardown.
bool FDreamShaderDivergenceFunctionTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString FunctionName = MakeUniqueTestAssetName(TEXT("F_AutoDiverge"));
	const FString ObjectPath = MakeAutomationObjectPath(FunctionName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(
			*this,
			FunctionName + TEXT(".dsf"),
			MakeDivergenceFunctionSource(FunctionName, TEXT("0.5")),
			SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("Function generation succeeds: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ true)))
	{
		return false;
	}

	UMaterialFunction* Function = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated function loads"), Function))
	{
		return false;
	}

	TestEqual(
		TEXT("A freshly generated function classifies as Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Function)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	// An asset-level field the rebuild reapplies from the source block's settings.
	Function->Description = TEXT("Edited by hand");
	TestEqual(
		TEXT("Editing the description reads as divergence"),
		static_cast<int32>(ClassifyGeneratedAsset(Function)),
		static_cast<int32>(EDreamShaderDigestState::Diverged));

	const int32 EditedExpressionCount = Function->GetExpressions().Num();
	if (!WriteAutomationSourceFile(
			*this,
			FunctionName + TEXT(".dsf"),
			MakeDivergenceFunctionSource(FunctionName, TEXT("0.25")),
			SourceFilePath))
	{
		return false;
	}

	const bool bRebuilt = ::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ false);
	TestFalse(TEXT("A changed source does NOT rebuild over a hand-edited function"), bRebuilt);
	TestTrue(
		FString::Printf(TEXT("The refusal explains itself: %s"), *Message),
		Message.Contains(TEXT("edited by hand")));

	Function = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The refused function still exists"), Function))
	{
		return false;
	}
	TestEqual(
		TEXT("The refused rebuild left the function's graph untouched"),
		Function->GetExpressions().Num(),
		EditedExpressionCount);
	TestEqual(
		TEXT("The refused rebuild left the hand-edited description in place"),
		Function->Description,
		FString(TEXT("Edited by hand")));
	return true;
}

// ---------------------------------------------------------------------------------------------
// Atomic regeneration: a build that fails partway leaves the asset exactly as it was.
//
// The failure has to happen AFTER the teardown or these tests prove nothing, so they use an
// undefined identifier in the `Graph` body: the whole-file parse, the Settings validation and the
// Outputs validation are all gates that run BEFORE the asset is touched, but Graph statements are
// compiled one at a time by the graph builder, which runs after the old graph is gone.
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderAtomicRebuildMaterialTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Atomic.FailedMaterialRebuildRestoresGraph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderAtomicRebuildMaterialTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("AtomicMaterial"), TEXT("Automation"), TEXT("dsm"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoAtomic"));
	const FString ObjectPath = Fixture.MakeObjectPath(AssetName);
	UMaterial* Material = CompileDivergenceFixtureMaterial(*this, Fixture, AssetName, TEXT("vec3(1.0, 0.2, 0.2)"));
	if (!Material)
	{
		return false;
	}

	const int32 GoodExpressionCount = Material->GetExpressions().Num();
	const FString GoodDigest = BuildOutputDigest(Material);
	const FString GoodDigestText = BuildOutputDigestText(Material);
	if (!TestTrue(TEXT("The good build produced a non-empty graph"), GoodExpressionCount > 0))
	{
		return false;
	}
	// The source declares Domain="UI"; the reset pass restores MD_Surface before Settings is
	// reapplied, so this is state a failed build passes through and has to come back from.
	TestEqual(TEXT("The good build applied Domain=UI"), static_cast<int32>(Material->MaterialDomain.GetValue()), static_cast<int32>(MD_UI));

	// Parses as a file, fails as a graph: the undefined identifier is a bind error, which the pipeline reports before the
	// emitter touches the asset -- so what this pins in 2.0 is that a failed build leaves the asset exactly as it was.
	const FString BrokenSource = FString::Printf(TEXT(R"(
Shader(Name="%s")
{
    Properties = {
        vec3 Tint = vec3(1.0, 0.2, 0.2);
    }

    Settings = {
        Backend = "Graph";
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = ThisIdentifierIsNotDefinedAnywhere;
    }
}
)"), *Fixture.MakeLegacyAssetName(AssetName));

	if (!Fixture.WriteSource(*this, BrokenSource))
	{
		return false;
	}

	FString Message;
	const bool bRebuilt = CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, /*bForce*/ true);
	if (!TestFalse(FString::Printf(TEXT("A broken Graph body fails the build: %s"), *Message), bRebuilt))
	{
		return false;
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The material survives a failed rebuild"), Material))
	{
		return false;
	}

	TestEqual(TEXT("The failed rebuild left every node in place"), Material->GetExpressions().Num(), GoodExpressionCount);
	TestEqual(TEXT("The failed rebuild restored the material's settings"), static_cast<int32>(Material->MaterialDomain.GetValue()), static_cast<int32>(MD_UI));

	// The strongest statement available: not "roughly the same shape" but "the same asset".
	if (!TestEqual(TEXT("The failed rebuild restored the asset byte-for-byte, by digest"), BuildOutputDigest(Material), GoodDigest))
	{
		ReportFirstDigestDifference(*this, GoodDigestText, BuildOutputDigestText(Material));
	}
	TestEqual(
		TEXT("The restored material still classifies as Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Material)),
		static_cast<int32>(EDreamShaderDigestState::Generated));
	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderAtomicRebuildFunctionTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.Atomic.FailedFunctionRebuildRestoresGraph",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The case with teeth. A function emptied by a failed build takes its call sites with it, because
// they read their pins from the live asset — and the pin GUIDs are what keeps those call sites wired.
bool FDreamShaderAtomicRebuildFunctionTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	// A material function always saves in 2.0, so it compiles in a scratch package root that deletes it afterwards.
	FDreamShaderCompile2Fixture Fixture(TEXT("AtomicFunction"), TEXT("Automation"), TEXT("dsf"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString FunctionName = MakeUniqueTestAssetName(TEXT("F_AutoAtomic"));
	const FString ObjectPath = Fixture.MakeObjectPath(FunctionName);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

	if (!Fixture.WriteSource(*this, MakeDivergenceFunctionSourceNamed(Fixture.MakeLegacyAssetName(FunctionName), TEXT("0.5"))))
	{
		return false;
	}

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("Function compile succeeds: %s"), *Message),
			CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Message, /*bForce*/ true)))
	{
		return false;
	}

	UMaterialFunction* Function = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Compiled function loads"), Function))
	{
		return false;
	}

	const int32 GoodExpressionCount = Function->GetExpressions().Num();
	const FString GoodDigest = BuildOutputDigest(Function);
	const FString GoodDigestText = BuildOutputDigestText(Function);
	const int32 GoodUsage = static_cast<int32>(Function->GetMaterialFunctionUsage());

	// The pin identity that keeps existing MaterialFunctionCall nodes wired.
	TMap<FName, FGuid> GoodInputIds;
	for (const TObjectPtr<UMaterialExpression>& Expression : Function->GetExpressions())
	{
		if (UMaterialExpressionFunctionInput* Input = Cast<UMaterialExpressionFunctionInput>(Expression))
		{
			GoodInputIds.Add(Input->InputName, Input->Id);
		}
	}
	if (!TestTrue(TEXT("The good build produced at least one function input pin"), GoodInputIds.Num() > 0))
	{
		return false;
	}

	const FString BrokenSource = FString::Printf(TEXT(R"(
ShaderFunction(Name="%s")
{
    Inputs = {
        vec3 InColor;
    }

    Outputs = {
        vec3 OutColor;
    }

    Graph = {
        OutColor = (InColor * ThisIdentifierIsNotDefinedAnywhere);
    }
}
)"), *Fixture.MakeLegacyAssetName(FunctionName));

	if (!Fixture.WriteSource(*this, BrokenSource))
	{
		return false;
	}

	const bool bRebuilt = CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Message, /*bForce*/ true);
	if (!TestFalse(FString::Printf(TEXT("A broken Graph body fails the function build: %s"), *Message), bRebuilt))
	{
		return false;
	}

	Function = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The function survives a failed rebuild"), Function))
	{
		return false;
	}

	TestEqual(TEXT("The failed rebuild left every node in place"), Function->GetExpressions().Num(), GoodExpressionCount);
	TestEqual(TEXT("The failed rebuild restored the function usage"), static_cast<int32>(Function->GetMaterialFunctionUsage()), GoodUsage);
	if (!TestEqual(TEXT("The failed rebuild restored the asset byte-for-byte, by digest"), BuildOutputDigest(Function), GoodDigest))
	{
		ReportFirstDigestDifference(*this, GoodDigestText, BuildOutputDigestText(Function));
	}

	int32 MatchedPins = 0;
	for (const TObjectPtr<UMaterialExpression>& Expression : Function->GetExpressions())
	{
		if (UMaterialExpressionFunctionInput* Input = Cast<UMaterialExpressionFunctionInput>(Expression))
		{
			if (const FGuid* GoodId = GoodInputIds.Find(Input->InputName))
			{
				TestEqual(
					FString::Printf(TEXT("Pin '%s' keeps its GUID, so call sites stay wired"), *Input->InputName.ToString()),
					Input->Id,
					*GoodId);
				++MatchedPins;
			}
		}
	}
	TestEqual(TEXT("Every input pin came back"), MatchedPins, GoodInputIds.Num());
	return true;
}

// ---------------------------------------------------------------------------------------------
// The build key: what the regeneration skip actually compares.
//
// It fingerprints the source IN THE CONTEXT THAT COMPILES IT. Everything folded in is an input that
// changes what a given source produces, and a missing one makes the skip check answer "still
// current" about an asset that is not.
// ---------------------------------------------------------------------------------------------

namespace UE::DreamShader::Editor::Private::Tests
{
	/** Flips DefaultBackend to something it is definitely not, and puts it back. Deliberately not
	 *  FScopedDreamShaderGraphBackendPin: that pins to Graph, so on a project already set to Graph it
	 *  would change nothing and the test would pass without testing anything. */
	struct FScopedDreamShaderBackendFlip
	{
		EDreamShaderDefaultBackend SavedBackend;

		FScopedDreamShaderBackendFlip()
			: SavedBackend(GetMutableDefault<UDreamShaderSettings>()->DefaultBackend)
		{
			GetMutableDefault<UDreamShaderSettings>()->DefaultBackend =
				SavedBackend == EDreamShaderDefaultBackend::Graph
					? EDreamShaderDefaultBackend::ThinCustom
					: EDreamShaderDefaultBackend::Graph;
		}

		~FScopedDreamShaderBackendFlip()
		{
			GetMutableDefault<UDreamShaderSettings>()->DefaultBackend = SavedBackend;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderBuildKeyCoversContextTest,
	"DreamShader.Compiler.BuildKey.CoversCompileContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderBuildKeyCoversContextTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	const FString SourceText = TEXT("Shader(Name=\"Docs/M_BuildKey\") { Graph = { } }");

	// The touched-define set is the second half of the key, so every comparison that varies something
	// else has to hold it fixed. Empty is the truthful value for this source rather than a stand-in
	// for "unavailable": it carries no directives, so preparing it reads no defines at all.
	const UE::DreamShader::FDreamShaderDefineValueMap NoDefines;

	const FString BaselineKey = BuildSourceHash(SourceText, NoDefines);
	TestFalse(TEXT("The key is non-empty"), BaselineKey.IsEmpty());
	TestEqual(TEXT("The key is stable for an unchanged context"), BuildSourceHash(SourceText, NoDefines), BaselineKey);

	// Different text, same context.
	TestNotEqual(
		TEXT("Editing the source changes the key"),
		BuildSourceHash(SourceText + TEXT(" // edited"), NoDefines),
		BaselineKey);

	// Same text, different backend. This is the case that used to need its own forced rebuild sweep
	// bolted on, precisely because the key could not see it.
	{
		FScopedDreamShaderBackendFlip BackendFlip;
		TestNotEqual(
			TEXT("Changing the default backend changes the key"),
			BuildSourceHash(SourceText, NoDefines),
			BaselineKey);
	}
	TestEqual(TEXT("Putting the backend back restores the key"), BuildSourceHash(SourceText, NoDefines), BaselineKey);

	// Same text, different mapping table.
	{
		UDreamShaderSettings* Settings = GetMutableDefault<UDreamShaderSettings>();
		const TMap<FString, TEnumAsByte<EMaterialShadingModel>> SavedMappings = Settings->ShadingModelMappings;
		ON_SCOPE_EXIT { Settings->ShadingModelMappings = SavedMappings; };

		Settings->ShadingModelMappings.Add(TEXT("DreamShaderAutomationMapping"), MSM_Unlit);
		TestNotEqual(
			TEXT("Adding a shading-model mapping changes the key"),
			BuildSourceHash(SourceText, NoDefines),
			BaselineKey);
	}
	TestEqual(
		TEXT("Removing the mapping again restores the key, so the key does not depend on map order"),
		BuildSourceHash(SourceText, NoDefines),
		BaselineKey);

	// Same text, different defines. This is the one input the hashed text is structurally unable to
	// carry: SourceText arrives POST-CUT, so the branches a `#if` discarded are already gone from it.
	// Flipping a define and flipping it back therefore reproduces text byte-identical to what an
	// earlier stamp hashed, while the asset on disk was generated under whichever define set was live
	// then. Without the defines in the key, "the text matches" stops meaning "the asset is current".
	{
		UE::DreamShader::FDreamShaderDefineValueMap TouchedDefines;
		TouchedDefines.Add(TEXT("DREAMSHADER_AUTOMATION_SWITCH"), TEXT("1"));
		TestNotEqual(
			TEXT("Reading a define changes the key even when the source text is unchanged"),
			BuildSourceHash(SourceText, TouchedDefines),
			BaselineKey);
	}

	// The undefined sentinel has to key differently from a real value, and this is the assertion that
	// pins it. A name read while it had no definition is recorded, not skipped -- if it were skipped,
	// its map entry would be absent, adding that name to the settings table later would leave the key
	// untouched, and the asset would silently keep the branch it was built with. That failure has no
	// symptom until someone wonders why their new switch does nothing.
	{
		UE::DreamShader::FDreamShaderDefineValueMap ReadWhileUndefined;
		ReadWhileUndefined.Add(
			TEXT("DREAMSHADER_AUTOMATION_SWITCH"),
			UE::DreamShader::GDreamShaderUndefinedDefineSentinel);

		UE::DreamShader::FDreamShaderDefineValueMap ReadWithAValue;
		ReadWithAValue.Add(TEXT("DREAMSHADER_AUTOMATION_SWITCH"), TEXT("1"));

		TestNotEqual(
			TEXT("The undefined sentinel keys differently from the same name carrying a value"),
			BuildSourceHash(SourceText, ReadWhileUndefined),
			BuildSourceHash(SourceText, ReadWithAValue));
		TestNotEqual(
			TEXT("A name read while undefined keys differently from never having been read"),
			BuildSourceHash(SourceText, ReadWhileUndefined),
			BaselineKey);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Line endings are not part of the build key.
//
// Git checks one commit out with CRLF on Windows with core.autocrlf and with LF elsewhere. A key that
// hashed the CR made each checkout call the other's assets stale, and the editor regenerated and
// resaved them at every start. The key folds CRLF and lone CR to LF; the key a CRLF checkout used to
// stamp (BuildLegacySourceHash) is still accepted, so upgrading does not rebuild a CRLF project.
// ---------------------------------------------------------------------------------------------

namespace UE::DreamShader::Editor::Private::Tests::LineEndingKeys
{
	/** Three spellings of one text: LF, CRLF, and every terminator at once (CRLF, a lone CR, LF). */
	struct FLineEndingCopies
	{
		FString Lf;
		FString Crlf;
		FString Mixed;
	};

	inline FLineEndingCopies MakeLineEndingCopies(const FString& LfText)
	{
		FLineEndingCopies Copies;
		Copies.Lf = LfText;
		Copies.Crlf = LfText.Replace(TEXT("\n"), TEXT("\r\n"), ESearchCase::CaseSensitive);

		TArray<FString> Lines;
		LfText.ParseIntoArray(Lines, TEXT("\n"), /*bCullEmpty*/ false);
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			Copies.Mixed += Lines[Index];
			if (Index + 1 < Lines.Num())
			{
				static const TCHAR* const Terminators[] = { TEXT("\r\n"), TEXT("\r"), TEXT("\n") };
				const TCHAR* Terminator = Terminators[Index % 3];
				// A lone CR before an empty line that ends in LF would spell CRLF -- one line end, not two -- so a lone CR
				// only ever ends a line followed by text.
				if (Index % 3 == 1 && Lines[Index + 1].IsEmpty())
				{
					Terminator = TEXT("\r\n");
				}
				Copies.Mixed += Terminator;
			}
		}
		return Copies;
	}

	inline FString MakeLineEndingHeader()
	{
		return TEXT("// The header half: a key that missed its line endings would still differ through it.\n")
			TEXT("\n")
			TEXT("float LineEndingProbe_Scale(float x, float k)\n")
			TEXT("{\n")
			TEXT("    return x * k;\n")
			TEXT("}\n");
	}

	inline FString MakeLineEndingMaterial(const FString& HeaderFileName, const FString& MaterialName, const TCHAR* Gain)
	{
		return FString::Printf(
			TEXT("// One source in three line-ending spellings must build under one key.\n")
			TEXT("#include \"%s\"\n")
			TEXT("\n")
			TEXT("#pragma material(Domain = \"Surface\", ShadingModel = \"Unlit\")\n")
			TEXT("\n")
			TEXT("uniform float Gain = %s;\n")
			TEXT("\n")
			TEXT("export void %s(inout material Base)\n")
			TEXT("{\n")
			TEXT("    float2 uv = UE.TexCoord(Index = 0);\n")
			TEXT("    float v = LineEndingProbe_Scale(uv.x, Gain);\n")
			TEXT("    Base.EmissiveColor = float3(v, v, v);\n")
			TEXT("}\n"),
			*HeaderFileName,
			Gain,
			*MaterialName);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderBuildKeyIgnoresLineEndingsTest,
	"DreamShader.Compiler.BuildKey.IgnoresLineEndings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderBuildKeyIgnoresLineEndingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests::LineEndingKeys;

	const UE::DreamShader::FDreamShaderDefineValueMap NoDefines;
	const FLineEndingCopies Copies = MakeLineEndingCopies(MakeLineEndingMaterial(TEXT("Probe.dsh"), TEXT("M_Probe"), TEXT("2.0")));
	TestTrue(TEXT("the CRLF copy has CRs"), Copies.Crlf.Contains(TEXT("\r\n")));
	TestTrue(TEXT("the mixed copy has a lone CR"), Copies.Mixed.Contains(TEXT("\r")) && Copies.Mixed.Replace(TEXT("\r\n"), TEXT("")).Contains(TEXT("\r")));

	TestEqual(TEXT("CRLF folds to LF"), NormalizeSourceLineEndings(Copies.Crlf), Copies.Lf);
	TestEqual(TEXT("CRLF, lone CR and LF together fold to LF"), NormalizeSourceLineEndings(Copies.Mixed), Copies.Lf);
	TestEqual(TEXT("LF text is left as it is"), NormalizeSourceLineEndings(Copies.Lf), Copies.Lf);
	TestEqual(TEXT("a trailing lone CR ends a line"), NormalizeSourceLineEndings(TEXT("a\rb\r")), FString(TEXT("a\nb\n")));
	TestEqual(TEXT("CR CR LF is two line ends"), NormalizeSourceLineEndings(TEXT("a\r\r\nb")), FString(TEXT("a\n\nb")));

	const FString LfKey = BuildSourceHash(Copies.Lf, NoDefines);
	TestEqual(TEXT("the CRLF copy keys as the LF copy"), BuildSourceHash(Copies.Crlf, NoDefines), LfKey);
	TestEqual(TEXT("the mixed copy keys as the LF copy"), BuildSourceHash(Copies.Mixed, NoDefines), LfKey);

	// A changed text still moves the key, whatever its line endings.
	const FLineEndingCopies Edited = MakeLineEndingCopies(MakeLineEndingMaterial(TEXT("Probe.dsh"), TEXT("M_Probe"), TEXT("3.0")));
	TestNotEqual(TEXT("an edit moves the LF key"), BuildSourceHash(Edited.Lf, NoDefines), LfKey);
	TestNotEqual(TEXT("an edit moves the CRLF key"), BuildSourceHash(Edited.Crlf, NoDefines), LfKey);
	TestNotEqual(TEXT("an edit moves the mixed key"), BuildSourceHash(Edited.Mixed, NoDefines), LfKey);
	TestEqual(TEXT("the edited copies agree with each other"), BuildSourceHash(Edited.Crlf, NoDefines), BuildSourceHash(Edited.Lf, NoDefines));
	// Joining two lines is an edit, not a line ending: the fold must not swallow a line break.
	TestNotEqual(TEXT("removing a line break moves the key"), BuildSourceHash(TEXT("a\r\nb"), NoDefines), BuildSourceHash(TEXT("ab"), NoDefines));

	// The legacy key: what a DreamShader that hashed the CRs stamped. None for LF text, where the keys agree.
	TestTrue(TEXT("LF text has no legacy key"), BuildLegacySourceHash(Copies.Lf, NoDefines).IsEmpty());
	const FString LegacyCrlfKey = BuildLegacySourceHash(Copies.Crlf, NoDefines);
	TestFalse(TEXT("CRLF text has a legacy key"), LegacyCrlfKey.IsEmpty());
	TestNotEqual(TEXT("the legacy CRLF key is not the current key"), LegacyCrlfKey, LfKey);
	TestNotEqual(TEXT("the legacy mixed key is not the legacy CRLF key"), BuildLegacySourceHash(Copies.Mixed, NoDefines), LegacyCrlfKey);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderBuildKeyLineEndingCheckoutsTest,
	"DreamShader.Compiler.BuildKey.LineEndingCheckouts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The same through the compile: one `.dss` and its `.dsh`, rewritten in place in each spelling, resolve to one key; an
// asset built from the LF copy is current for the CRLF copy; an asset stamped with the legacy CRLF key is current for
// the CRLF copy and stale for the LF one, which is the one rebuild that converges a mixed team.
bool FDreamShaderBuildKeyLineEndingCheckoutsTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;
	using namespace UE::DreamShader::Editor::Private::Tests::LineEndingKeys;
	namespace Compiler = ::UE::DreamShader::Editor::Compiler;

	FDreamShaderCompile2Fixture Fixture(TEXT("LineEndings"), TEXT("Automation"), TEXT("dss"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString MaterialName = MakeUniqueTestAssetName(TEXT("M_AutoLineEndings"));
	const FString HeaderFileName = MaterialName + TEXT("_Probe.dsh");
	const FString ObjectPath = Fixture.MakeObjectPath(MaterialName);
	Fixture.TrackObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);

	const FLineEndingCopies Material = MakeLineEndingCopies(MakeLineEndingMaterial(HeaderFileName, MaterialName, TEXT("2.0")));
	const FLineEndingCopies Header = MakeLineEndingCopies(MakeLineEndingHeader());

	// Writes both files in the given spellings, then resolves the key the compile would stamp.
	auto Resolve = [&](const FString& MaterialText, const FString& HeaderText, Compiler::FDreamShaderProductResolution& OutResolution) -> bool
	{
		FString HeaderFilePath;
		if (!Fixture.WriteSiblingSource(*this, HeaderFileName, HeaderText, HeaderFilePath) || !Fixture.WriteSource(*this, MaterialText))
		{
			return false;
		}
		OutResolution = Compiler::FDreamShaderProductResolution();
		return TestTrue(TEXT("the source resolves"), Compiler::ResolveDreamShaderSourceProducts(Fixture.GetSourceFilePath(), OutResolution))
			&& TestFalse(TEXT("the resolution has a key"), OutResolution.SourceHash.IsEmpty());
	};

	Compiler::FDreamShaderProductResolution Lf;
	Compiler::FDreamShaderProductResolution Crlf;
	Compiler::FDreamShaderProductResolution Mixed;
	Compiler::FDreamShaderProductResolution CrlfHeaderOnly;
	if (!Resolve(Material.Lf, Header.Lf, Lf)
		|| !Resolve(Material.Crlf, Header.Crlf, Crlf)
		|| !Resolve(Material.Mixed, Header.Mixed, Mixed)
		|| !Resolve(Material.Lf, Header.Crlf, CrlfHeaderOnly))
	{
		return false;
	}
	TestEqual(TEXT("the CRLF checkout keys as the LF one"), Crlf.SourceHash, Lf.SourceHash);
	TestEqual(TEXT("the mixed checkout keys as the LF one"), Mixed.SourceHash, Lf.SourceHash);
	TestEqual(TEXT("a CRLF header under an LF file keys as the LF one"), CrlfHeaderOnly.SourceHash, Lf.SourceHash);
	TestTrue(TEXT("the LF checkout has no legacy key"), Lf.LegacySourceHash.IsEmpty());
	TestFalse(TEXT("the CRLF checkout has a legacy key"), Crlf.LegacySourceHash.IsEmpty());
	TestNotEqual(TEXT("the CRLF checkout's legacy key is the old, different one"), Crlf.LegacySourceHash, Crlf.SourceHash);

	Compiler::FDreamShaderProductResolution Edited;
	const FLineEndingCopies EditedMaterial = MakeLineEndingCopies(MakeLineEndingMaterial(HeaderFileName, MaterialName, TEXT("3.0")));
	if (!Resolve(EditedMaterial.Crlf, Header.Crlf, Edited))
	{
		return false;
	}
	TestNotEqual(TEXT("an edit moves the key"), Edited.SourceHash, Lf.SourceHash);
	Compiler::FDreamShaderProductResolution EditedHeader;
	if (!Resolve(Material.Crlf, Header.Crlf + TEXT("\r\n// edited\r\n"), EditedHeader))
	{
		return false;
	}
	TestNotEqual(TEXT("an edit of the header moves the key"), EditedHeader.SourceHash, Lf.SourceHash);

	// Built from the LF checkout, then compiled from the CRLF one: skipped.
	// The report is read after the compile that wrote it, never in the same call's arguments.
	FString Message;
	auto CompileSkips = [&]() -> bool
	{
		const bool bCompiled = CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Message);
		return bCompiled && Message.Contains(TEXT("source hash is unchanged"));
	};
	Compiler::FDreamShaderProductResolution Unused;
	if (!Resolve(Material.Lf, Header.Lf, Unused))
	{
		return false;
	}
	const bool bBuilt = CompileDreamShaderTestAssets(Fixture.GetSourceFilePath(), Message, /*bForce*/ true);
	if (!TestTrue(FString::Printf(TEXT("the LF checkout builds: %s"), *Message), bBuilt))
	{
		return false;
	}
	UObject* Asset = LoadObject<UObject>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("the material was built"), Asset))
	{
		return false;
	}
	TestEqual(TEXT("it is stamped with the LF key"), GetGeneratedAssetSourceHash(Asset), Lf.SourceHash);
	if (!Resolve(Material.Crlf, Header.Crlf, Unused))
	{
		return false;
	}
	TestTrue(TEXT("the CRLF checkout calls it current"), IsGeneratedAssetSourceCurrent(Asset, Fixture.GetSourceFilePath(), Crlf.SourceHash, Crlf.LegacySourceHash));
	const bool bSkippedCurrent = CompileSkips();
	TestTrue(FString::Printf(TEXT("the CRLF checkout skips it: %s"), *Message), bSkippedCurrent);

	// Stamped by an earlier DreamShader from the CRLF checkout: current there, stale for the LF checkout.
	ApplySourceMetadata(Asset, Fixture.GetSourceFilePath(), Crlf.LegacySourceHash);
	const bool bSkippedLegacy = CompileSkips();
	TestTrue(FString::Printf(TEXT("the CRLF checkout skips a legacy-stamped asset: %s"), *Message), bSkippedLegacy);
	TestEqual(TEXT("skipping leaves the legacy stamp alone"), GetGeneratedAssetSourceHash(Asset), Crlf.LegacySourceHash);
	TestFalse(TEXT("the LF checkout calls a legacy-stamped asset stale"), IsGeneratedAssetSourceCurrent(Asset, Fixture.GetSourceFilePath(), Lf.SourceHash, Lf.LegacySourceHash));
	TestFalse(TEXT("an edit is not excused by a legacy key"), IsGeneratedAssetSourceCurrent(Asset, Fixture.GetSourceFilePath(), Edited.SourceHash, Edited.LegacySourceHash));
	return true;
}

// ---------------------------------------------------------------------------------------------
// Compile order: a batch is sorted so that dependencies compile first.
//
// A .dsm that calls a ShaderFunction binds its call node against the LIVE UMaterialFunction asset,
// so compiling the caller first binds it against the previous version of that function's interface.
// ---------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDependencyOrderTest,
	"DreamShader.Compiler.Order.DependenciesCompileFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDependencyOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString Prefix = MakeUniqueTestAssetName(TEXT("Order"));

	// A shared header, a function file that imports it, and a material that imports the function:
	// the shape a real project has, and the one whose order matters.
	const FString HeaderName = Prefix + TEXT("_Shared.dsh");
	const FString FunctionName = Prefix + TEXT("_Fn.dsf");
	const FString MaterialName = Prefix + TEXT("_Mat.dsm");

	FString HeaderPath;
	FString FunctionPath;
	FString MaterialPath;
	if (!WriteAutomationSourceFile(*this, HeaderName, TEXT("// shared declarations\n"), HeaderPath)
		|| !WriteAutomationSourceFile(*this, FunctionName, FString::Printf(TEXT("import \"%s\";\n"), *HeaderName), FunctionPath)
		|| !WriteAutomationSourceFile(*this, MaterialName, FString::Printf(TEXT("import \"%s\";\n"), *FunctionName), MaterialPath))
	{
		return false;
	}
	Artifacts.AddSourceFile(HeaderPath);
	Artifacts.AddSourceFile(FunctionPath);
	Artifacts.AddSourceFile(MaterialPath);

	// Handed in exactly backwards, so passing cannot be an accident of the input order.
	TArray<FString> Batch = { MaterialPath, FunctionPath, HeaderPath };
	FDreamShaderDependencyGraphService::SortByDependencyOrder(Batch);

	if (!TestEqual(TEXT("Sorting keeps every file"), Batch.Num(), 3))
	{
		return false;
	}

	const int32 HeaderIndex = Batch.IndexOfByKey(UE::DreamShader::NormalizeSourceFilePath(HeaderPath));
	const int32 FunctionIndex = Batch.IndexOfByKey(UE::DreamShader::NormalizeSourceFilePath(FunctionPath));
	const int32 MaterialIndex = Batch.IndexOfByKey(UE::DreamShader::NormalizeSourceFilePath(MaterialPath));

	TestTrue(TEXT("Every file is still in the batch"), HeaderIndex != INDEX_NONE && FunctionIndex != INDEX_NONE && MaterialIndex != INDEX_NONE);
	TestTrue(TEXT("The header compiles before the function that imports it"), HeaderIndex < FunctionIndex);
	TestTrue(TEXT("The function compiles before the material that imports it"), FunctionIndex < MaterialIndex);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDependencyOrderCycleTest,
	"DreamShader.Compiler.Order.CycleDoesNotHangOrDropFiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An import cycle is the import loader's to reject, with its own diagnostic. The sorter's only job is
// to not hang on one and to not quietly lose a file on the way.
bool FDreamShaderDependencyOrderCycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString Prefix = MakeUniqueTestAssetName(TEXT("Cycle"));
	const FString FirstName = Prefix + TEXT("_A.dsh");
	const FString SecondName = Prefix + TEXT("_B.dsh");

	FString FirstPath;
	FString SecondPath;
	if (!WriteAutomationSourceFile(*this, FirstName, FString::Printf(TEXT("import \"%s\";\n"), *SecondName), FirstPath)
		|| !WriteAutomationSourceFile(*this, SecondName, FString::Printf(TEXT("import \"%s\";\n"), *FirstName), SecondPath))
	{
		return false;
	}
	Artifacts.AddSourceFile(FirstPath);
	Artifacts.AddSourceFile(SecondPath);

	TArray<FString> Batch = { FirstPath, SecondPath };
	FDreamShaderDependencyGraphService::SortByDependencyOrder(Batch);

	TestEqual(TEXT("A cycle keeps every file"), Batch.Num(), 2);
	TestTrue(
		TEXT("Both files survive the sort"),
		Batch.Contains(UE::DreamShader::NormalizeSourceFilePath(FirstPath))
			&& Batch.Contains(UE::DreamShader::NormalizeSourceFilePath(SecondPath)));
	return true;
}

// ---------------------------------------------------------------------------------------------
// Only one process per project writes generated assets to disk.
//
// The bridge's ownership lock decides which. What is testable in one process is the consequence:
// a compile that would land on disk leaves the asset alone when this process is not the write owner.
// ---------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderWriteOwnerDeferralTest,
	"DreamShader.Compiler.Persistence.NonWriteOwnerLeavesDiskAssetAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderWriteOwnerDeferralTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoWriteOwner"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	const FString StampedHashBefore = GetGeneratedAssetSourceHash(Material);
	const FString DigestBefore = BuildOutputDigest(Material);

	if (!WriteAutomationSourceFile(
			*this,
			AssetName + TEXT(".dsm"),
			MakeDivergenceMaterialSource(AssetName, TEXT("vec3(0.1, 0.9, 0.4)")),
			SourceFilePath))
	{
		return false;
	}

	FString Message;
	{
		// Stand in for "another editor holds Bridge/owner.lock".
		TestTrue(TEXT("A process is the write owner by default"), MayWriteGeneratedAssetsToDisk());
		SetMayWriteGeneratedAssetsToDisk(false);
		ON_SCOPE_EXIT { SetMayWriteGeneratedAssetsToDisk(true); };

		// Reported as a skip, not a failure: a second editor is a legitimate way to work, and only the
		// shared file is off limits to it.
		TestTrue(
			FString::Printf(TEXT("The compile is skipped rather than failed: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ false, /*bEphemeralThinCustom*/ true));
		TestTrue(
			FString::Printf(TEXT("The skip says who owns writing: %s"), *Message),
			Message.Contains(TEXT("owns this project's DreamShader bridge")));
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The asset is still there"), Material))
	{
		return false;
	}
	TestEqual(TEXT("The asset was not rebuilt"), BuildOutputDigest(Material), DigestBefore);
	TestEqual(TEXT("The asset was not re-stamped"), GetGeneratedAssetSourceHash(Material), StampedHashBefore);
	TestFalse(TEXT("The package was not even dirtied"), Material->GetOutermost()->IsDirty());

	// And the owner still writes it, so the deferral is about ownership and nothing else.
	TestTrue(
		FString::Printf(TEXT("The write owner rebuilds the same source: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ false, /*bEphemeralThinCustom*/ true));
	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (TestNotNull(TEXT("The rebuilt asset loads"), Material))
	{
		TestNotEqual(TEXT("The write owner's rebuild took"), BuildOutputDigest(Material), DigestBefore);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// An open asset editor blocks a rebuild.
//
// FMaterialEditor does not edit the asset: it duplicates it into a transient UPreviewMaterial and
// copies that duplicate back on Apply or Save. So an editor that was open across a rebuild holds a
// pre-rebuild copy, and the next Apply silently reverts everything the rebuild did.
// ---------------------------------------------------------------------------------------------

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FDreamShaderOpenEditorBlocksRebuildTest,
	UE::DreamShader::Editor::Private::Tests::FDreamShaderCompile2CorpusTestBase,
	"DreamShader.Compiler.OpenEditor.OpenAssetEditorBlocksRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderOpenEditorBlocksRebuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("OpenEditor"), TEXT("Automation"), TEXT("dsm"));
	AddExpectedError(Fixture.GetPackagePath(), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoOpenEditor"));
	UMaterial* Material = CompileDivergenceFixtureMaterial(*this, Fixture, AssetName, TEXT("vec3(1.0, 0.2, 0.2)"));
	if (!Material)
	{
		return false;
	}

	TestFalse(TEXT("Nothing is open on a freshly generated asset"), IsGeneratedAssetOpenInEditor(Material));

	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
	if (!AssetEditorSubsystem)
	{
		AddWarning(TEXT("No AssetEditorSubsystem in this environment; the open-editor gate was not exercised."));
		return true;
	}

	AssetEditorSubsystem->OpenEditorForAsset(Material);
	if (!IsGeneratedAssetOpenInEditor(Material))
	{
		// Opening a material editor needs more of the editor than a headless automation run always
		// has. Skipping loudly beats a test that fails for reasons unrelated to the gate.
		AddWarning(TEXT("A material editor could not be opened in this environment; the open-editor gate was not exercised."));
		return true;
	}

	// Move the source, so the compile is not skipped by the source hash before it reaches the gate.
	if (!Fixture.WriteSource(*this, MakeDivergenceMaterialSourceNamed(Fixture.MakeLegacyAssetName(AssetName), TEXT("vec3(0.1, 0.9, 0.4)"))))
	{
		AssetEditorSubsystem->CloseAllEditorsForAsset(Material);
		return false;
	}

	FString Message;
	const bool bRebuiltWhileOpen = CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, /*bForce*/ true);
	TestFalse(TEXT("A rebuild is refused while an asset editor is open"), bRebuiltWhileOpen);
	TestTrue(
		FString::Printf(TEXT("The refusal says why: %s"), *Message),
		Message.Contains(TEXT("open in an asset editor")));

	AssetEditorSubsystem->CloseAllEditorsForAsset(Material);
	TestFalse(TEXT("The editor closed"), IsGeneratedAssetOpenInEditor(Material));

	// And the same compile goes through once it is closed — the gate is the only thing that stopped it.
	TestTrue(
		FString::Printf(TEXT("The rebuild succeeds once the editor is closed: %s"), *Message),
		CompileDreamShaderTestMaterial(Fixture.GetSourceFilePath(), Message, /*bForce*/ true));
	return true;
}

// ---------------------------------------------------------------------------------------------
// Storage decides the mode: an asset that exists on disk is rebuilt on disk, even when the compile
// asked for memory-only. The editor asks for memory-only on EVERY compile, so before this an asset
// with a file behind it was rebuilt in place, in memory, and then had its dirty flag cleared —
// leaving an object that matched neither the file nor anything that would ever be written, and that
// reported itself clean.
// ---------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderPersistedAssetRebuiltOnDiskTest,
	"DreamShader.Compiler.Persistence.DiskBackedAssetIsRebuiltOnDisk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderPersistedAssetRebuiltOnDiskTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoPersisted"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	// A persisted build, i.e. what the commandlet or a Materialize action produces.
	FString SourceFilePath;
	UMaterial* Material = GenerateDivergenceTestMaterial(
		*this, Artifacts, AssetName, ObjectPath, TEXT("vec3(1.0, 0.2, 0.2)"), SourceFilePath);
	if (!Material)
	{
		return false;
	}

	const FString PackageName = Material->GetOutermost()->GetName();
	if (!TestTrue(TEXT("The persisted build put a file on disk"), FPackageName::DoesPackageExist(PackageName)))
	{
		return false;
	}

	const FString StampedHashBefore = GetGeneratedAssetSourceHash(Material);
	const FString DigestBefore = BuildOutputDigest(Material);
	TestFalse(TEXT("A persisted build stamps a source hash"), StampedHashBefore.IsEmpty());

	if (!WriteAutomationSourceFile(
			*this,
			AssetName + TEXT(".dsm"),
			MakeDivergenceMaterialSource(AssetName, TEXT("vec3(0.1, 0.9, 0.4)")),
			SourceFilePath))
	{
		return false;
	}

	// The editor's own call shape: Ephemeral allowed, unforced.
	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("A compile of a disk-backed asset succeeds: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ false, /*bEphemeralThinCustom*/ true)))
	{
		return false;
	}

	Material = LoadObject<UMaterial>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The material still loads"), Material))
	{
		return false;
	}

	TestNotEqual(TEXT("The rebuild actually took: the graph changed"), BuildOutputDigest(Material), DigestBefore);

	// Both paths stamp a hash now, so the hash moving only says the rebuild happened; the
	// discriminator for WHICH path is below -- a persisted rebuild saves (package clean, file present)
	// where an Ephemeral one clears the dirty flag and writes nothing.
	const FString StampedHashAfter = GetGeneratedAssetSourceHash(Material);
	TestFalse(TEXT("The rebuild left a source hash stamped"), StampedHashAfter.IsEmpty());
	TestNotEqual(TEXT("The rebuild re-stamped the source hash"), StampedHashAfter, StampedHashBefore);

	// And the honesty check: nothing pending, because it was saved rather than dirty-flag-cleared.
	TestFalse(TEXT("The package is not left dirty"), Material->GetOutermost()->IsDirty());
	TestTrue(TEXT("The asset still exists on disk"), FPackageName::DoesPackageExist(PackageName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderEphemeralAssetStaysEphemeralTest,
	"DreamShader.Compiler.Persistence.EphemeralAssetStaysEphemeral",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The other half of the same rule: an asset with no file behind it must not acquire one. Since 2.0 only a ThinCustom
// product has a memory-only state (a Graph material or a function always saves), so the rule is pinned on one: the
// UDreamShaderMaterialInstance, whose hidden base lives in the transient package while it is Ephemeral.
bool FDreamShaderEphemeralAssetStaysEphemeralTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoMemoryOnly"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(
Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        vec3 Tint = vec3(1.0, 0.2, 0.2);
    }

    Settings = {
        Backend = "ThinCustom";
        Domain = "UI";
        ShadingModel = "Unlit";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = Tint;
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("In-memory compile succeeds: %s"), *Message),
			CompileDreamShaderTestAssets(SourceFilePath, Message, /*bForce*/ false, /*bEphemeralThinCustom*/ true)))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = FindObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The memory-only ThinCustom instance exists"), Instance))
	{
		return false;
	}

	TestFalse(TEXT("No file was written for a memory-only material"), FPackageName::DoesPackageExist(Instance->GetOutermost()->GetName()));
	// A memory-only build stamps its hash like a saved one: an unchanged source is skipped on save,
	// and the explicit rebuild routes (Recompile, Clean Generated Shaders, a recompile request)
	// force past it. The browser reads the same stamp to say whether the asset is current.
	TestFalse(TEXT("A memory-only build stamps a source hash"), GetGeneratedAssetSourceHash(Instance).IsEmpty());
	TestFalse(TEXT("A memory-only material is not left dirty"), Instance->GetOutermost()->IsDirty());
	TestEqual(
		TEXT("A memory-only material is still recognized as ours, so the divergence gate applies"),
		static_cast<int32>(ClassifyGeneratedAsset(Instance)),
		static_cast<int32>(EDreamShaderDigestState::Generated));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceInstanceOverrideTest,
	"DreamShader.Compiler.Divergence.InstanceOverrideIsDetected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A parameter tuned on a generated instance is seen, and classified as Tweaked rather than Diverged
// -- the instance exists to be tuned, so this must not lock the source out of rebuilding. What used
// to be the data-loss half of it (ClearParameterValuesEditorOnly wiping the value) is covered by the
// capture/restore in DreamShaderTweakedTests.cpp; what this asserts is the classification alone.
bool FDreamShaderDivergenceInstanceOverrideTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString AssetName = MakeUniqueTestAssetName(TEXT("M_AutoDivergeInstance"));
	const FString ObjectPath = MakeAutomationObjectPath(AssetName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	const FString Source = FString::Printf(TEXT(R"(Shader(Name="DreamShaderTests/Automation/%s", Root="Game")
{
    Properties = {
        ScalarParameter Boost = 0.5;
    }

    Settings = {
        Backend = "ThinCustom";
        ShadingModel = "Unlit";
        BlendMode = "Opaque";
    }

    Outputs = {
        vec3 Color;
        Base.EmissiveColor = Color;
    }

    Graph = {
        Color = vec3(Boost, Boost, Boost);
    }
}
)"), *AssetName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, AssetName + TEXT(".dsm"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
			FString::Printf(TEXT("ThinCustom generation succeeds: %s"), *Message),
			::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestMaterial(SourceFilePath, Message, /*bForce*/ true)))
	{
		return false;
	}

	UDreamShaderMaterialInstance* Instance = LoadObject<UDreamShaderMaterialInstance>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated ThinCustom instance loads"), Instance))
	{
		return false;
	}

	TestEqual(
		TEXT("A freshly generated instance classifies as Generated"),
		static_cast<int32>(ClassifyGeneratedAsset(Instance)),
		static_cast<int32>(EDreamShaderDigestState::Generated));

	UMaterialEditingLibrary::SetMaterialInstanceScalarParameterValue(Instance, TEXT("Boost"), 0.9f);
	TestEqual(
		TEXT("Tuning a parameter on the generated instance reads as Tweaked, not divergence"),
		static_cast<int32>(ClassifyGeneratedAsset(Instance)),
		static_cast<int32>(EDreamShaderDigestState::Tweaked));

	// And Tweaked is not a refusal: the gate every generation entry point runs answers only to
	// Diverged, so the override cannot lock this source out of rebuilding.
	UE::DreamShader::FDreamShaderError DivergenceError;
	TestTrue(
		TEXT("A tweaked instance still passes the divergence gate"),
		CheckGeneratedAssetNotDiverged(Instance, DivergenceError));
	return true;
}



IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderFunctionInputOrderIsDeterministicTest,
	"DreamShader.Compiler.Function.InputOrderSurvivesTiedSortPriority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Pin order is load-bearing and SortPriority alone does not carry it.
//
// UMaterialFunction::GetInputsAndOutputs sorts with TArray::Sort -- introsort, not stable -- so two
// inputs that share a SortPriority come out in an order decided by the pre-sort arrangement.
// UMaterialExpressionMaterialFunctionCall binds by that order whenever the stored input GUIDs do not
// match, which is exactly what a rebuild produces, so a tie silently rewires every caller. The
// damage lands in the calling material: a float that arrives on a StaticBool pin is reported as
// "Cannot cast from static bool to float", naming the function but never the pin, and the function
// itself compiles clean.
//
// So the generator has to leave no ties. This declares two inputs at the same authored priority and
// requires that the source's order is what survives.
bool FDreamShaderFunctionInputOrderIsDeterministicTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader;
	using namespace UE::DreamShader::Editor;
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;

	FScopedDreamShaderGraphBackendPin BackendPin;

	FScopedDreamShaderAutomationArtifacts Artifacts;
	const FString FunctionName = MakeUniqueTestAssetName(TEXT("F_InputOrder"));
	const FString ObjectPath = MakeAutomationObjectPath(FunctionName);
	Artifacts.AddObjectPath(ObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, ObjectPath);
	AddExpectedAutomationCleanupWarnings(*this);

	// Second and third share a priority; First is pulled ahead by a lower one, so the test covers
	// both that authored priorities still win and that a tie falls back to declaration order.
	const FString Source = FString::Printf(TEXT(R"(
ShaderFunction(Name="DreamShaderTests/Automation/%s")
{
    Inputs = {
        float First [
            SortPriority=-1;
        ];
        opt StaticBool Second = false [
            SortPriority=0;
        ];
        opt float Third = 0.5 [
            SortPriority=0;
        ];
    }

    Outputs = {
        float Result;
    }

    Graph = {
        Result = UE.Expression(Class="StaticSwitch", OutputType="float", True=Third, False=First, Value=Second);
    }
}
)"), *FunctionName);

	FString SourceFilePath;
	if (!WriteAutomationSourceFile(*this, FunctionName + TEXT(".dsf"), Source, SourceFilePath))
	{
		return false;
	}
	Artifacts.AddSourceFile(SourceFilePath);

	FString Message;
	if (!TestTrue(
		FString::Printf(TEXT("Function generation succeeds: %s"), *Message),
		::UE::DreamShader::Editor::Private::Tests::CompileDreamShaderTestAssets(SourceFilePath, Message, true)))
	{
		return false;
	}

	UMaterialFunction* GeneratedFunction = LoadObject<UMaterialFunction>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("Generated function loads"), GeneratedFunction))
	{
		return false;
	}

	TArray<TPair<int32, FString>> InputsByPriority;
	for (auto&& ExpressionPtr : GeneratedFunction->GetExpressions())
	{
		if (const UMaterialExpressionFunctionInput* FunctionInput = Cast<UMaterialExpressionFunctionInput>(ExpressionPtr))
		{
			InputsByPriority.Emplace(FunctionInput->SortPriority, FunctionInput->InputName.ToString());
		}
	}

	if (!TestEqual(TEXT("All three inputs were generated"), InputsByPriority.Num(), 3))
	{
		return false;
	}

	// No two may share a priority, or the engine's unstable sort decides the order instead.
	TSet<int32> SeenPriorities;
	for (const TPair<int32, FString>& Input : InputsByPriority)
	{
		TestFalse(
			FString::Printf(TEXT("Input '%s' has a SortPriority no other input shares"), *Input.Value),
			SeenPriorities.Contains(Input.Key));
		SeenPriorities.Add(Input.Key);
	}

	InputsByPriority.Sort([](const TPair<int32, FString>& Left, const TPair<int32, FString>& Right)
	{
		return Left.Key < Right.Key;
	});

	TArray<FString> ActualOrder;
	for (const TPair<int32, FString>& Input : InputsByPriority)
	{
		ActualOrder.Add(Input.Value);
	}

	const TArray<FString> ExpectedOrder = { TEXT("First"), TEXT("Second"), TEXT("Third") };
	TestEqual(
		FString::Printf(TEXT("Pin order follows the source, got [%s]"), *FString::Join(ActualOrder, TEXT(", "))),
		ActualOrder,
		ExpectedOrder);

	return true;
}


#endif // WITH_DEV_AUTOMATION_TESTS
