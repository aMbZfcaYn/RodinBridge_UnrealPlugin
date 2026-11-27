# Rodin add-on for Unreal

### Introduction

The Rodin add-on for Unreal is a powerful integration tool that supports most of the functions available on [Rodin's webpage](https://hyper3d.ai), allowing users to access image-based generation capabilities directly within the Unreal environment. It enables users to replace target images, adjust generation settings, utilize ControlNet with selected objects, and choose between automatic and manual generation modes—all while maintaining a seamless workflow between Unreal and the Rodin web interface through the convenient floating window functionality.

### Overview

The Rodin Bridge for Unreal integrates Rodin's powerful AI-based 3D generation capabilities directly into your Unreal. This integration consists of two main components:

<figure><img src="source/maincomponents.png" alt=""><figcaption></figcaption></figure>


### Installation

**Requirements**

Unreal Engine 5.5.4, 5.7.4, 5.8.4 or 5.9.0 on Windows / Win64, with a separate build for each engine. The task-panel Blueprint assets remain saved with UE 5.5 to support these builds. Other engine versions and platforms require separate validation.

**Step-by-step Instruction**

1. Unzip the .zip file to any folder. The extracted folder contains the plugin named 'Rodin'.

2. Navigate to your project's root directory (where the [yourProjectName].uprojectfile is located).

3. Create a folder named 'Plugins'(if it does not exist), and place the extracted 'Rodin' folder inside it.

4. Launch Unreal Engine, open your project, and enable the plugin under ​Edit -> Plugins​​.



### Generation versions

Both task panels support Gen-1.5, Gen-2 and Gen-2.5. New panels default to **Gen-2.5 / Medium / 4K**.

- **Gen-1.5:** Default, Detail, Smooth and Fast. Fast uses 1K textures.
- **Gen-2:** Brilliant generation without a thinking-effort setting.
- **Gen-2.5:** Extreme-Low, Low, Medium, High and Extreme-High thinking effort. Requests use `mode: "Brilliant"` and the matching `brilliant_mode` value.

Gen-2.5 also supports Legacy or Native textures (with an independent Native texture mode), Off/HD/8K enhancement, and De-light. Basic and High export tiers show 2K/4K by default, 4K/8K with 8K enhancement, and 6K/12K with Native Extreme High. Extreme High forces enhancement Off. The selected tier survives mode/version changes; Gen-1.5 Fast temporarily uses 1K. The WebSocket compatibility values remain `2K` for Basic, `4K` for High, and `1K` for Fast.

Raw/Quad polygon limits follow the selected version. The 10-million polygon option is available only for Gen-2.5 / Raw / Extreme-High. Switching to another version, effort or topology clears an unavailable high-polygon selection.

The panel uses the same configuration for single-image, multi-image and text generation, and for webpage material/export configuration. The latest configuration sent to the webpage is recorded without image data or prompts in `Saved/Rodin/last-submitted-config.json` (generation) or `Saved/Rodin/last-export-config.json` (export).

### Browser bridge connection

Opening either task panel automatically starts the local WebSocket listener on port **61893**. The Rodin webpage can connect and export an existing asset without first clicking Generate. Opening a panel does not submit a generation request or open a browser. Generate opens the webpage when no browser is connected.

Both panel layouts share one listener. Incoming messages are handled by the panel that most recently submitted a task, or the first open panel before any submission. Closing one layout keeps the other connected; closing the last panel releases the listener. A webpage disconnect leaves the listener available for reconnection. If the port is occupied, the panel shows an error; release the port and click Generate to retry.

### Large model transfers

The browser bridge accepts messages up to **512 MiB** by default (including JSON and Base64). This allows approximately 384 MiB of raw model data, less JSON overhead. Both task panels use the same native limit. An optional `[Rodin.Transport]` section in the project's `Config/DefaultEngine.ini` can set `MaxIncomingMessageMiB`; the accepted range is 1-1024 MiB. Restart the bridge after changing it.

Transport logs include received byte counts, effective limits and disconnect reasons. Large/Base64 Blueprint messages are summarized instead of being printed in full. On disconnect the panel clears the stale connection and pending send state, enables retry, and keeps the generation settings. Reconnect the webpage and Export the existing result to retry without generating again.

### Builds and import paths

Current packages are in `.build/releases/UE5.5.4-Win64/`, `.build/releases/UE5.7.4-Win64/`, `.build/releases/UE5.8.4-Win64/` and `.build/releases/UE5.9.0-Win64/`. Each directory contains the `Rodin` plugin, a standard installation ZIP, test reports, logs and a SHA-256 manifest. Extract the matching ZIP into your project's `Plugins` folder. Do not mix binaries between engine versions.

To rebuild and validate a release, run `tools/Build-Release.ps1 -EngineRoot "<engine directory>"`. Builds and isolated test projects stay under `.build/work`; historical output is under `.build/archive`.

The bridge requests FBX for generation and webpage exports. Returned models are imported into `/Game/RodinBridge` with their accompanying textures. A rigged FBX can contain multiple takes, and separate animation FBX files in the same transfer are imported on the main mesh’s skeleton. Each imported take becomes its own Animation Sequence. Legacy USDZ replies continue to use the USD importer. Model source paths are quoted safely, including spaces and Unicode. Import failure and empty actor selection stop placement and restore the panel for retry.

### Basic Usage

The Rodin add-on integrates most Rodin's generation functions directly in UnrealEngine. Operation requires interaction in both UnrealEngine and the Rodin webpage.

**Single Image Generation**

1. Click 'replace' to add/replace image you want to generate the 3D asset with.

2. Choose 'None' in ControlNet options and choose 'One Click' for the fastest generation experience. The rest of the settings are identical to those on Rodin webpage.

3. Once they are adjusted, click 'Submit' to begin the process.

<figure><img src="source/singleImage.jpg" alt=""><figcaption></figcaption></figure>

The Rodin webpage will automatically appear if not already open. On the Rodin webpage, activate the floating window using the toggle switch.

You can monitor the generation process in the floating window. The generated asset will be automatically imported into Unreal scene.

<figure><img src="source/web.jpg" alt=""><figcaption></figcaption></figure>

You can also import featured assets or generated assets by hovering on the target asset and press the emerged 'Export' button.

<figure><img src="source/floatingwindow1.jpg" alt=""><figcaption></figcaption></figure>

### Advanced Functions

**ControlNet:**

To enable ControlNet, select an object in scene and choose your desired ControlNet mode. You can then adjust ControlNet settings as needed (identical to Rodin webpage settings).

<figure><img src="source/controlnet.jpg" alt=""><figcaption></figcaption></figure>

**Multiview Mode:**

You can use 'Load Image' to add more images as the input for generation. Rodin will automatically process them as the input for multi-view generation.

<figure><img src="source/multi.jpg" alt=""><figcaption></figcaption></figure>

**Generation Mode:**

You can choose between One Click mode and Manual mode.

**One Click**: Process runs without step-by-step guidance.

<figure><img src="source/Oneclick.jpg" alt=""><figcaption></figcaption></figure>

**Manual**: Requires step-by-step operation in the floating window. The process is identical to that on Rodin webpage.

<figure><img src="source/manul.jpg" alt=""><figcaption></figcaption></figure>

