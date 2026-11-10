#include "RodinImport.h"
#include "RodinImportPanel.h"
#include "RodinGenerationSettings.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/Selection.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "K2Node_CallFunction.h"
#include "K2Node_IfThenElse.h"
#include "Components/TextBlock.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"
#include "UObject/Package.h"
#include "IPythonScriptPlugin.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
    FString PythonString(const FString& Text)
    {
        TArray<TSharedPtr<FJsonValue>> Values{MakeShared<FJsonValueString>(Text)};
        FString Json; FJsonSerializer::Serialize(Values, TJsonWriterFactory<>::Create(&Json)); return Json + TEXT("[0]");
    }
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinImportGraphTest, "Rodin.Import.PanelWiringAndFailureRecovery", Flags)
bool FRodinImportGraphTest::RunTest(const FString& Parameters)
{
    for (const TCHAR* Name : {TEXT("TaskPanel"), TEXT("TaskPanel_wide")})
    {
        auto* BP = LoadObject<UBlueprint>(nullptr, *FString::Printf(TEXT("/Rodin/%s.%s"), Name, Name));
        if (!TestNotNull(TEXT("Task panel"), BP)) return false;
        FString Error;
        const bool Dirty = BP->GetOutermost()->IsDirty();
        if (!TestTrue(TEXT("Import repair succeeds"), RodinImportPanel::Apply(BP, Error))) { AddError(Error); return false; }
        int32 Before = 0, After = 0, ImportCalls = 0, Gates = 0, SelectedCalls = 0;
        TArray<UEdGraph*> Graphs = BP->UbergraphPages; Graphs.Append(BP->FunctionGraphs);
        for (auto* Graph : Graphs)
        {
            Before += Graph->Nodes.Num();
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                if (Node->NodeComment == TEXT("Rodin.Import.SuccessGate") || Node->NodeComment == TEXT("Rodin.Import.SelectionGate")) ++Gates;
                if (auto* C = Cast<UK2Node_CallFunction>(Node))
                {
                    if (C->GetFunctionName() == TEXT("ExecutePythonCommand"))
                    {
                        auto* Input = C->FindPin(TEXT("PythonCommand"));
                        if (Input && Input->LinkedTo.Num() == 1 && Input->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Import.PackagePath"))
                        {
                            ++ImportCalls;
                            auto* Then = C->FindPinChecked(TEXT("then"));
                            TestTrue(TEXT("Import success checked before continuation"), Then->LinkedTo.Num() == 1 && Then->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Import.SuccessGate"));
                            TestTrue(TEXT("Python success is consumed"), !C->FindPinChecked(TEXT("ReturnValue"))->LinkedTo.IsEmpty());
                        }
                    }
                    if (C->GetFunctionName() == TEXT("GetSelectedActors") && Graph->GetName() == TEXT("handleMessages"))
                    {
                        ++SelectedCalls; auto* Exec = C->FindPinChecked(TEXT("execute"));
                        TestTrue(TEXT("Empty selection cannot reach actor array read"), Exec->LinkedTo.Num() == 1 && Exec->LinkedTo[0]->GetOwningNode()->NodeComment == TEXT("Rodin.Import.SelectionGate"));
                    }
                }
            }
        }
        TestEqual(TEXT("One actual model import"), ImportCalls, 1); TestEqual(TEXT("Import and placement guards"), Gates, 2); TestEqual(TEXT("One actor selection read guarded"), SelectedCalls, 1);
        TestTrue(TEXT("Repeat adaptation"), RodinImportPanel::Apply(BP, Error));
        for (auto* Graph : Graphs) After += Graph->Nodes.Num();
        TestEqual(TEXT("No duplicate nodes"), After, Before); TestEqual(TEXT("Dirty state preserved"), BP->GetOutermost()->IsDirty(), Dirty);
        auto* Panel = CreateWidget<URodinTaskPanel>(GEditor->GetEditorWorldContext().World(), TSubclassOf<UUserWidget>(BP->GeneratedClass.Get()));
        Panel->TakeWidget();
        auto* Pending = FindFProperty<FBoolProperty>(Panel->GetClass(), TEXT("willSend")); Pending->SetPropertyValue_InContainer(Panel, true);
        auto* Submit = Panel->GetWidgetFromName(TEXT("Submit_BTN")); Submit->SetIsEnabled(false);
        Panel->HandleImportFailure();
        TestFalse(TEXT("Failed import is not resubmitted"), Pending->GetPropertyValue_InContainer(Panel));
        TestTrue(TEXT("Failed import enables retry"), Submit->GetIsEnabled());
        TestTrue(TEXT("Failure is visible"), Cast<UTextBlock>(Panel->GetWidgetFromName(TEXT("TaskQueue")))->GetText().ToString().Contains(TEXT("failed")));
        Panel->RemoveFromParent();
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRodinImportPathTest, "Rodin.Import.RealUsdWithSpacesAndQuotedPaths", Flags)
bool FRodinImportPathTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("Destination is an Unreal asset path"), URodinImport::DestinationPath(), FString(TEXT("/Game/RodinBridge")));
    IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
    if (!TestNotNull(TEXT("Python plugin"), Python) || !TestTrue(TEXT("Python available"), Python->IsPythonAvailable())) return false;
    const FString FixtureFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Rodin import fixture ' quoted"));
    IFileManager::Get().MakeDirectory(*FixtureFolder, true);
    const FString File = FixtureFolder / TEXT("RodinImportPathFixture.usda");
    const FString USD = TEXT("#usda 1.0\n(\n defaultPrim = \"Model\"\n metersPerUnit = 1\n upAxis = \"Z\"\n)\ndef Xform \"Model\" {\n def Cube \"Cube\" {\n double size = 1\n }\n}\n");
    if (!TestTrue(TEXT("Write local USD fixture"), FFileHelper::SaveStringToFile(USD, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return false;
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*File); };
    const FString Command = URodinImport::BuildImportCommand(File);
    TestFalse(TEXT("Project filesystem path not used as import destination"), Command.Contains(TEXT("project_dir()")) || Command.Contains(TEXT("Content/RodinBridge")));
    TestTrue(TEXT("Actual import succeeds"), Python->ExecPythonCommand(*Command));
    TestTrue(TEXT("Actual import returned assets"), Python->ExecPythonCommand(TEXT("assert asset_paths and all(p.startswith('/Game/RodinBridge/') for p in asset_paths)")));
    const FString SourceProbe = FString::Printf(TEXT("assert ROOT_LAYER_FILENAME == %s"), *PythonString(File));
    TestTrue(TEXT("Source path preserved exactly"), Python->ExecPythonCommand(*SourceProbe));
    const FString UnicodePath = TEXT("D:/project with spaces/模型/it's a model.usdz");
    const FString UnicodeCommand = URodinImport::BuildImportCommand(UnicodePath);
    FString PathSetup; UnicodeCommand.Split(TEXT("if not os.path.isfile"), &PathSetup, nullptr);
    TestTrue(TEXT("Unicode source path is encoded without alteration"), Python->ExecPythonCommand(*(PathSetup + TEXT("\nassert ROOT_LAYER_FILENAME == ") + PythonString(UnicodePath))));
    // Check missing-file errors without logging an expected Python exception as an engine test error.
    const FString MissingCommand = URodinImport::BuildImportCommand(File + TEXT(".missing"));
    const FString Wrapped = FString::Printf(TEXT("_rodin_missing_caught = False\ntry:\n    exec(%s)\nexcept RuntimeError:\n    _rodin_missing_caught = True\nassert _rodin_missing_caught\n"), *PythonString(MissingCommand));
    TestTrue(TEXT("Missing model stops with an actionable exception"), Python->ExecPythonCommand(*Wrapped));
    TArray<TWeakObjectPtr<AActor>> Previous;
    for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It) if (auto* A = Cast<AActor>(*It)) Previous.Add(A);
    GEditor->SelectNone(false, true, false);
    TestFalse(TEXT("No actor selection is rejected"), URodinImport::HasSelectedActor());
    for (const auto& A : Previous) if (A.IsValid()) GEditor->SelectActor(A.Get(), true, false);
    return true;
}
#endif
