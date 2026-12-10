module;

#include "generated/graphics/shaders_generated.h"

#include "flatbuffers/idl.h"

#include "ankerl/unordered_dense.h"

#include "core/Log.h"

#include "Core.h"

export module CR.Engine.Graphics.Shaders;

import CR.Engine.Graphics.Context;
import CR.Engine.Graphics.GraphicsThread;
import CR.Engine.Graphics.Utils;

import CR.Engine.Assets;
import CR.Engine.Core;
import CR.Engine.Platform;

import std;
import std.compat;

export namespace CR::Engine::Graphics::Shaders {
	void Initialize();
	void Shutdown();

	VkShaderModule GetShader(uint64_t a_shaderHash);
}    // namespace CR::Engine::Graphics::Shaders

module :private;

namespace ceasset = CR::Engine::Assets;
namespace cecore  = CR::Engine::Core;
namespace cegraph = CR::Engine::Graphics;
namespace ceplat  = CR::Engine::Platform;

namespace fs = std::filesystem;

using namespace std::chrono_literals;
using namespace std::literals;

namespace {
	constexpr std::string_view c_shaderCompileFolder = "conjure_shaders"sv;

	ankerl::unordered_dense::map<uint64_t, VkShaderModule> m_shaderModules;

	ceplat::MemoryMappedFile CompileShader(const fs::path a_srcPath, const fs::path& a_workingFile) {
		std::string cliArgs = std::format("\"{}\" -o \"{}\"", a_srcPath.string(), a_workingFile.string());

		ceplat::Process glslc("glslc.exe", cliArgs.c_str());
		if(!glslc.WaitForClose(60s)) {
			CR_ERROR("glslc shader compiler did not complete after 60s");
			return {};
		}
		auto exitCode = glslc.GetExitCode();

		if(!exitCode.has_value() || exitCode.value() != 0) {
			CR_ERROR("failed to compile shader {}", a_srcPath.string());
			return {};
		}

		return ceplat::MemoryMappedFile(a_workingFile);
	}
}    // namespace

void cegraph::Shaders::Initialize() {
	std::atomic_flag shaderModuleCreated;
	// don't block on first wait call, as no previous task first time;
	shaderModuleCreated.test_and_set();

	const auto& rootPath = ceasset::GetEngineRootPath();

	std::vector<fs::path> workingFiles;
	auto getNextWorkingFile = [&] {
		std::string fileName = std::format("conjure_compiled_shader_{}.spirv", workingFiles.size());
		workingFiles.emplace_back(fs::temp_directory_path() / fileName);
		return workingFiles.back();
	};

	flatbuffers::Parser parser = ceasset::GetData(cecore::C_Hash64("Graphics/shaders.json"), SCHEMAS_SHADERS);

	auto shaders = Flatbuffers::GetShaders(parser.builder_.GetBufferPointer());

	for(const auto& shader : *shaders->shaders()) {
		auto workingFile = getNextWorkingFile();
		auto spirvFile   = CompileShader(rootPath / shader->path()->string_view(), workingFile);

		shaderModuleCreated.wait(false);
		shaderModuleCreated.clear();
		uint64_t shaderHash    = cecore::Hash64(shader->name()->string_view());
		std::string shaderPath = shader->path()->str();
		GraphicsThread::EnqueueTask(
		    [shaderHash, shaderPath, spirvFile = std::move(spirvFile)]() {
			    VkShaderModuleCreateInfo shaderInfo;
			    ClearStruct(shaderInfo);
			    shaderInfo.pCode    = (uint32_t*)spirvFile.data();
			    shaderInfo.codeSize = spirvFile.size();

			    VkShaderModule shaderModule;
			    auto result = vkCreateShaderModule(GetContext().Device, &shaderInfo, nullptr, &shaderModule);
			    CR_ASSERT(result == VK_SUCCESS, "failed to load shader {}", shaderPath);
			    m_shaderModules.emplace(shaderHash, shaderModule);
		    },
		    shaderModuleCreated);
	}

	shaderModuleCreated.wait(false);
	for(const auto& workingFile : workingFiles) { fs::remove(workingFile); }
}

void cegraph::Shaders::Shutdown() {
	for(const auto& shader : m_shaderModules) {
		vkDestroyShaderModule(GetContext().Device, shader.second, nullptr);
	}
}

VkShaderModule cegraph::Shaders::GetShader(uint64_t a_shaderHash) {
	auto shader = m_shaderModules.find(a_shaderHash);
	if(shader != m_shaderModules.end()) { return shader->second; }
	CR_ERROR("Could not find shader");
	return nullptr;
}
