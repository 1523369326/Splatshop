
void SplatEditor::makeGettingStarted(){
	auto editor = SplatEditor::instance;
	auto& settings = editor->settings;
	auto& state = editor->state;

	if(settings.showGettingStarted){

		ImVec2 kernelWindowSize = {720, 660};
		ImGui::SetNextWindowPos({10, 100}, ImGuiCond_FirstUseEver);
		ImGui::SetNextWindowSize(kernelWindowSize, ImGuiCond_FirstUseEver);

		if(ImGui::Begin("Getting Started")){

			
			ImGui::Text("Loading a scene");
			ImGui::Text("- Drop Gaussian or point cloud PLY, OBJ/glTF meshes, and animated TSOG clips together.");
			ImGui::Text("- Select a TSOG layer to pause, seek, loop, or change its playback speed.");
			ImGui::Text("- You can also pass one or more file paths to SplatEditor at startup.");
			ImGui::Text("- Double-click a layer to frame it. Use its eye to toggle visibility.");

			// ImGui::Text("");

			ImGui::Text("Limitations");
			ImGui::Text("- Academic Prototype -> expect Bugs");

			ImGui::Text("");

			ImGui::Text("Alternatives");
			ImGui::Text("- Check out Supersplat!");

		}

		ImGui::End();
	
	}

}
