export module CR.Engine.Platform;

export import CR.Engine.Platform.FileRequest;
export import CR.Engine.Platform.Guid;
export import CR.Engine.Platform.MemoryMappedFile;
export import CR.Engine.Platform.PathUtils;
export import CR.Engine.Platform.Process;
export import CR.Engine.Platform.SharedLibrary;

export namespace CR::Engine::Platform {
	void Initialize();
	void Update();
	void Shutdown();
}    // namespace CR::Engine::Platform

module :private;

namespace ceplat = CR::Engine::Platform;

void ceplat::Initialize() {
	FileRequest::Internal::initialize();
}

void ceplat::Update() {
	FileRequest::Internal::update();
}

void ceplat::Shutdown() {
	FileRequest::Internal::shutdown();
}