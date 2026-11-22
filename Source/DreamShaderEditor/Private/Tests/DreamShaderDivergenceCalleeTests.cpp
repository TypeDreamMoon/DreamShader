// Copyright (c) 2026 TypeDreamMoon. All rights reserved.
//
// A material function that calls another one holds a MaterialFunctionCall node, and part of what that node shows is
// the CALLEE's: the names, types and order of its pins, and transient pointers to the callee's FunctionInput and
// FunctionOutput nodes. Rebuilding the callee replaces those nodes and may reorder or extend its pins; none of that is
// an edit of the caller. The caller's digest used to read it as one -- its call node's inputs were named by the
// engine's GetInputName, which appends the input's type only while the pointer to the callee's input node is alive --
// so a caller whose callee had been rebuilt read as hand-edited (DSH8115), and its next compile was refused.
//
// The test drives that sequence with the real compiler: build a callee and its caller, rebuild the callee, and check
// that the caller is still Generated and still compiles; then that a hand edit of the call node itself is still caught.

#include "Tests/DreamShaderTestCommon.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DreamShaderGeneratedAssets.h"
// GetDreamShaderExpressionInputCount: GetInputsView is deprecated in 5.8, CountInputs does not exist before 5.5.
#include "DreamShaderMaterialExpressionCompat.h"

#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialFunction.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::DreamShader::Editor::Private::Tests
{
	// Fixture helpers shared with DreamShaderAutomationTests.cpp (defined there, external linkage).
	FString MakeUniqueTestAssetName(const TCHAR* Prefix);
	void AddExpectedNewAssetProbeWarnings(FAutomationTestBase& Test, const FString& ObjectPath);
	void AddExpectedAutomationCleanupWarnings(FAutomationTestBase& Test);
}

namespace UE::DreamShader::Editor::Private::DivergenceCalleeTests
{
	/** The callee, first as one input and one output; Scale is the body change. */
	FString MakeCalleeSource(const FString& BlockName, const TCHAR* Scale)
	{
		return FString::Printf(TEXT(R"(
ShaderFunction(Name="%s")
{
    Inputs = { vec3 Colour; }
    Outputs = { vec3 Result; }
    Graph = { Result = Colour * %s; }
}
)"), *BlockName, Scale);
	}

	/**
	 * The callee with a pin added AHEAD of each existing one, so the caller's input and output indices both move once
	 * its call node is refreshed.
	 */
	FString MakeWiderCalleeSource(const FString& BlockName)
	{
		return FString::Printf(TEXT(R"(
ShaderFunction(Name="%s")
{
    Inputs = {
        float Gain;
        vec3 Colour;
    }
    Outputs = {
        float Luma;
        vec3 Result;
    }
    Graph = {
        Luma = Gain;
        Result = Colour * 0.25;
    }
}
)"), *BlockName);
	}

	/** The caller: a 1.x function that reaches the callee through a VirtualFunction. */
	FString MakeCallerSource(const FString& BlockName, const FString& CalleeBlockName, const TCHAR* Scale)
	{
		return FString::Printf(TEXT(R"(
VirtualFunction(Name="MF_Callee")
{
    Options = { Asset = Path(Game, "%s"); }
    Inputs = { float3 Colour; }
    Outputs = { float3 Result; }
}

ShaderFunction(Name="%s")
{
    Inputs = { vec3 InColor; }
    Outputs = { vec3 OutColor; }
    Graph = { OutColor = MF_Callee(InColor) * %s; }
}
)"), *CalleeBlockName, *BlockName, Scale);
	}

	UMaterialExpressionMaterialFunctionCall* FindCall(UMaterialFunction* Function)
	{
		for (const TObjectPtr<UMaterialExpression>& Expression : Function->GetExpressions())
		{
			if (UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression.Get()))
			{
				return Call;
			}
		}
		return nullptr;
	}

	UMaterialExpressionFunctionInput* FindFunctionInput(UMaterialFunction* Function)
	{
		for (const TObjectPtr<UMaterialExpression>& Expression : Function->GetExpressions())
		{
			if (UMaterialExpressionFunctionInput* Input = Cast<UMaterialExpressionFunctionInput>(Expression.Get()))
			{
				return Input;
			}
		}
		return nullptr;
	}

	FExpressionInput* FindCallInput(UMaterialExpressionMaterialFunctionCall* Call, const TCHAR* Name)
	{
		for (FFunctionExpressionInput& Input : Call->FunctionInputs)
		{
			if (Input.Input.InputName == FName(Name))
			{
				return &Input.Input;
			}
		}
		return nullptr;
	}

	/** The first line on which two digest texts differ, as an error: which field moved is the whole diagnosis. */
	void ReportDigestDifference(FAutomationTestBase& Test, const FString& Before, const FString& After)
	{
		TArray<FString> BeforeLines;
		TArray<FString> AfterLines;
		Before.ParseIntoArrayLines(BeforeLines, /*bCullEmpty*/ false);
		After.ParseIntoArrayLines(AfterLines, /*bCullEmpty*/ false);
		for (int32 Index = 0; Index < FMath::Min(BeforeLines.Num(), AfterLines.Num()); ++Index)
		{
			if (!BeforeLines[Index].Equals(AfterLines[Index], ESearchCase::CaseSensitive))
			{
				Test.AddError(FString::Printf(TEXT("Digest line %d differs:\n  before: %s\n  after : %s"), Index, *BeforeLines[Index], *AfterLines[Index]));
				return;
			}
		}
		if (BeforeLines.Num() != AfterLines.Num())
		{
			Test.AddError(FString::Printf(TEXT("Digest line count differs: %d before, %d after."), BeforeLines.Num(), AfterLines.Num()));
		}
	}

	int32 StateOf(UMaterialFunction* Function)
	{
		return static_cast<int32>(ClassifyGeneratedAsset(Function));
	}

	constexpr int32 Generated = static_cast<int32>(EDreamShaderDigestState::Generated);
	constexpr int32 Diverged = static_cast<int32>(EDreamShaderDigestState::Diverged);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FDreamShaderDivergenceCalleeRebuildTest,
	"DreamShader.Compiler.Divergence.CalleeRebuildIsNotDivergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDreamShaderDivergenceCalleeRebuildTest::RunTest(const FString& Parameters)
{
	using namespace UE::DreamShader::Editor::Private;
	using namespace UE::DreamShader::Editor::Private::Tests;
	using namespace UE::DreamShader::Editor::Private::DivergenceCalleeTests;

	FScopedDreamShaderGraphBackendPin BackendPin;
	FDreamShaderCompile2Fixture Fixture(TEXT("CalleeRebuild"), TEXT("Divergence"), TEXT("dsf"));
	AddExpectedAutomationCleanupWarnings(*this);

	const FString CalleeName = MakeUniqueTestAssetName(TEXT("MF_DivergeCallee"));
	const FString CallerName = MakeUniqueTestAssetName(TEXT("MF_DivergeCaller"));
	const FString CalleeObjectPath = Fixture.MakeObjectPath(CalleeName);
	const FString CallerObjectPath = Fixture.MakeObjectPath(CallerName);
	Fixture.TrackObjectPath(CalleeObjectPath);
	Fixture.TrackObjectPath(CallerObjectPath);
	// Also swallows every message that names either asset, so no assertion text below names one: the compile reports
	// go to AddInfo instead.
	AddExpectedNewAssetProbeWarnings(*this, CalleeObjectPath);
	AddExpectedNewAssetProbeWarnings(*this, CallerObjectPath);

	const FString CalleeBlock = Fixture.MakeLegacyAssetName(CalleeName);
	const FString CallerBlock = Fixture.MakeLegacyAssetName(CallerName);

	FString CalleeFilePath;
	FString Message;
	const auto Compile = [this, &Message](const TCHAR* What, const FString& FilePath, const bool bForce) -> bool
	{
		const bool bSucceeded = CompileDreamShaderTestAssets(FilePath, Message, bForce);
		AddInfo(FString::Printf(TEXT("%s: %s"), What, *Message));
		return TestTrue(What, bSucceeded);
	};

	if (!Fixture.WriteSiblingSource(*this, TEXT("Callee.dsf"), MakeCalleeSource(CalleeBlock, TEXT("0.5")), CalleeFilePath)
		|| !Compile(TEXT("The callee builds"), CalleeFilePath, /*bForce*/ true)
		|| !Fixture.WriteSource(*this, MakeCallerSource(CallerBlock, CalleeBlock, TEXT("2.0")))
		|| !Compile(TEXT("The caller builds"), Fixture.GetSourceFilePath(), /*bForce*/ true))
	{
		return false;
	}

	UMaterialFunction* Caller = LoadObject<UMaterialFunction>(nullptr, *CallerObjectPath);
	if (!TestNotNull(TEXT("The caller loads"), Caller) || !TestNotNull(TEXT("The caller holds a call node"), FindCall(Caller)))
	{
		return false;
	}
	// Held, as an asset somebody has open or a material references is: the collections below must clear the call
	// node's pointers into the callee, not take the caller itself.
	const TStrongObjectPtr<UMaterialFunction> KeepCaller(Caller);
	TestEqual(TEXT("A freshly built caller is Generated"), StateOf(Caller), Generated);
	const FString BuiltDigestText = BuildOutputDigestText(Caller);

	// 1. The callee's body changes. Its FunctionInput and FunctionOutput nodes are rebuilt, and the caller's call node
	//    keeps pointing at the old ones until a collection clears the pointers -- the state a caller is in whenever no
	//    loaded material that uses it was recompiled in between.
	if (!Fixture.WriteSiblingSource(*this, TEXT("Callee.dsf"), MakeCalleeSource(CalleeBlock, TEXT("0.25")), CalleeFilePath)
		|| !Compile(TEXT("The callee rebuilds with a new body"), CalleeFilePath, /*bForce*/ false))
	{
		return false;
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	{
		const UMaterialExpressionMaterialFunctionCall* Call = FindCall(Caller);
		AddInfo(FString::Printf(TEXT("After the callee's rebuild and a collection, the call node's first input still points at a callee node: %s"),
			Call && Call->FunctionInputs.Num() > 0 && Call->FunctionInputs[0].ExpressionInput ? TEXT("yes") : TEXT("no")));
	}
	if (!TestEqual(TEXT("Rebuilding the callee leaves the caller Generated"), StateOf(Caller), Generated))
	{
		ReportDigestDifference(*this, BuiltDigestText, BuildOutputDigestText(Caller));
	}

	// 2. What the false divergence actually cost: the caller's own next compile.
	if (!Fixture.WriteSource(*this, MakeCallerSource(CallerBlock, CalleeBlock, TEXT("3.0")))
		|| !Compile(TEXT("The caller rebuilds after its callee did"), Fixture.GetSourceFilePath(), /*bForce*/ false))
	{
		return false;
	}
	// Rebuilt in place, so this is the object held above.
	if (!TestTrue(TEXT("The caller is rebuilt in place"), LoadObject<UMaterialFunction>(nullptr, *CallerObjectPath) == Caller))
	{
		return false;
	}
	TestEqual(TEXT("The rebuilt caller is Generated"), StateOf(Caller), Generated);
	const FString RebuiltDigestText = BuildOutputDigestText(Caller);

	// 3. The callee grows a pin ahead of each of its pins, and the caller's call node is refreshed from it, as a
	//    material that uses the caller does when it recompiles: input and output indices move, the connections are
	//    carried across by pin id. The caller's own wiring is unchanged.
	if (!Fixture.WriteSiblingSource(*this, TEXT("Callee.dsf"), MakeWiderCalleeSource(CalleeBlock), CalleeFilePath)
		|| !Compile(TEXT("The callee rebuilds with a pin added ahead of each"), CalleeFilePath, /*bForce*/ false))
	{
		return false;
	}
	static_cast<UMaterialFunctionInterface*>(Caller)->UpdateFromFunctionResource();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	UMaterialExpressionMaterialFunctionCall* Call = FindCall(Caller);
	if (!TestNotNull(TEXT("The refreshed caller still holds its call node"), Call)
		|| !TestEqual(TEXT("The refreshed call node shows the callee's two inputs"), Call->FunctionInputs.Num(), 2)
		|| !TestEqual(TEXT("The refreshed call node shows the callee's two outputs"), Call->FunctionOutputs.Num(), 2))
	{
		return false;
	}
	// The engine renumbers what reads a call only inside the call's own function, so this holds only for a call node
	// that knows its function (CreateOwnedMaterialExpression).
	TestTrue(TEXT("The generated call node knows the function it is in"), Call->Function == Caller);
	{
		const UMaterialExpression* Reader = nullptr;
		int32 ReadOutput = INDEX_NONE;
		for (const TObjectPtr<UMaterialExpression>& Expression : Caller->GetExpressions())
		{
			for (int32 InputIndex = 0; Expression && Expression != Call && InputIndex < GetDreamShaderExpressionInputCount(Expression); ++InputIndex)
			{
				const FExpressionInput* Input = Expression->GetInput(InputIndex);
				if (Input && Input->Expression == Call)
				{
					Reader = Expression;
					ReadOutput = Input->OutputIndex;
				}
			}
		}
		TestTrue(TEXT("The refreshed caller still reads the callee's Result output"),
			Reader && Call->FunctionOutputs.IsValidIndex(ReadOutput) && Call->FunctionOutputs[ReadOutput].Output.OutputName == FName(TEXT("Result")));
	}
	if (!TestEqual(TEXT("A wider callee leaves the caller Generated"), StateOf(Caller), Generated))
	{
		ReportDigestDifference(*this, RebuiltDigestText, BuildOutputDigestText(Caller));
	}

	// 4. Hand edits of the call node itself are still edits.
	FExpressionInput* Colour = FindCallInput(Call, TEXT("Colour"));
	FExpressionInput* Gain = FindCallInput(Call, TEXT("Gain"));
	UMaterialExpressionFunctionInput* InColor = FindFunctionInput(Caller);
	if (!TestNotNull(TEXT("The call node has the Colour input"), Colour)
		|| !TestNotNull(TEXT("The call node has the Gain input"), Gain)
		|| !TestNotNull(TEXT("The caller has its function input"), InColor)
		|| !TestTrue(TEXT("Colour is wired by the generator"), Colour->Expression != nullptr))
	{
		return false;
	}

	const FExpressionInput WiredColour = *Colour;
	Colour->Expression = nullptr;
	TestEqual(TEXT("Disconnecting a call input by hand reads as divergence"), StateOf(Caller), Diverged);
	*Colour = WiredColour;
	TestEqual(TEXT("Reconnecting it makes the caller Generated again"), StateOf(Caller), Generated);

	Gain->Expression = InColor;
	Gain->OutputIndex = 0;
	TestEqual(TEXT("Wiring a call input the source left open reads as divergence"), StateOf(Caller), Diverged);
	Gain->Expression = nullptr;
	TestEqual(TEXT("Opening it again makes the caller Generated again"), StateOf(Caller), Generated);

	// The consumer of the call's output is rewired to the callee's other output.
	for (const TObjectPtr<UMaterialExpression>& Expression : Caller->GetExpressions())
	{
		if (!Expression || Expression == Call)
		{
			continue;
		}
		for (int32 InputIndex = 0; InputIndex < GetDreamShaderExpressionInputCount(Expression); ++InputIndex)
		{
			FExpressionInput* Input = Expression->GetInput(InputIndex);
			if (Input && Input->Expression == Call)
			{
				const int32 WiredOutput = Input->OutputIndex;
				Input->OutputIndex = WiredOutput == 0 ? 1 : 0;
				TestEqual(TEXT("Taking the call's other output by hand reads as divergence"), StateOf(Caller), Diverged);
				Input->OutputIndex = WiredOutput;
				TestEqual(TEXT("Taking the wired output again makes the caller Generated again"), StateOf(Caller), Generated);
				return true;
			}
		}
	}
	AddError(TEXT("Nothing in the caller reads the call node's output."));
	return true;
}

#endif
