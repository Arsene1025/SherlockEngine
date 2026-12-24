#include "pch.h"
#include "Editor/StatsPanel.h"
#include "Core/Engine.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include "RHI/Device.h"
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <format>
#include <string>
#include <vector>

namespace
{
	constexpr double kMB = 1024.0 * 1024.0;
	constexpr size_t kGraphFrames = 240;     // 그래프에 보이는 프레임 수
	constexpr size_t kLowFrames = 2000;      // 1% low 를 계산하는 최근 프레임 수
	constexpr uint32_t kSettleFrames = 10;   // 로딩 직후 빼는 프레임 수 (UsageLog 와 같음)
	const char* const kStatsPassNames[Profiler::PipelineStats_Count] = { "Shadow local", "Shadow CSM", "GBuffer", "Forward" };

	struct Counts
	{
		uint32_t draws = 0, indirectDraws = 0, pipelineSwitches = 0, barriers = 0;
	};

	struct Node
	{
		std::string name;
		int parent = -1;
		std::vector<int> children;
		// 이번 프레임
		float frameMs = 0.0f;
		Counts frameCounts;
		bool touched = false;
		// 주기 동안 모으는 값
		double sum = 0.0;
		float peak = 0.0f;
		uint32_t frames = 0;   // 이 구간이 돈 프레임 수
		// 보이는 값
		bool shown = false;
		float shownAvg = 0.0f, shownMax = 0.0f;
		Counts shownCounts;    // 마지막으로 돈 프레임의 값
	};

	// 구간 트리. 자식은 처음 나온 순서.
	struct Tree
	{
		std::vector<Node> nodes;
		std::vector<int> roots;
		uint32_t frames = 0;
		float totalAvg = 0.0f;   // 최상위 구간의 합

		int Find(int parent, const char* name)
		{
			std::vector<int>& siblings = parent < 0 ? roots : nodes[parent].children;
			for (const int index : siblings)
			{
				if (nodes[index].name == name) return index;
			}
			const int index = static_cast<int>(nodes.size());
			siblings.push_back(index);   // nodes 가 커지면 siblings 참조가 무효가 되므로 먼저 넣음
			Node node;
			node.name = name;
			node.parent = parent;
			nodes.push_back(std::move(node));
			return index;
		}

		template <typename Sample>
		void AddFrame(const std::vector<Sample>& samples)
		{
			m_map.assign(samples.size(), -1);
			for (size_t i = 0; i < samples.size(); ++i)
			{
				const Sample& sample = samples[i];
				const int parent = sample.parent >= 0 ? m_map[sample.parent] : -1;   // 부모는 항상 앞에 있음
				const int index = Find(parent, sample.name);
				m_map[i] = index;
				Node& node = nodes[index];
				if (!node.touched)
				{
					node.touched = true;
					node.frameMs = 0.0f;
					node.frameCounts = {};
				}
				node.frameMs += sample.milliseconds;   // 한 프레임에 여러 번 돌면 더함
				if constexpr (requires { sample.draws; })
				{
					node.frameCounts.draws += sample.draws;
					node.frameCounts.indirectDraws += sample.indirectDraws;
					node.frameCounts.pipelineSwitches += sample.pipelineSwitches;
					node.frameCounts.barriers += sample.barriers;
				}
			}
			for (Node& node : nodes)
			{
				if (!node.touched) continue;
				node.touched = false;
				node.sum += node.frameMs;
				node.peak = (std::max)(node.peak, node.frameMs);
				node.shownCounts = node.frameCounts;
				++node.frames;
			}
			++frames;
		}

		void Commit()
		{
			if (frames == 0) return;   // 새 결과가 없으면 앞의 값을 그대로 둠
			for (Node& node : nodes)
			{
				node.shown = node.frames > 0;
				node.shownAvg = static_cast<float>(node.sum / frames);
				node.shownMax = node.peak;
				node.sum = 0.0;
				node.peak = 0.0f;
				node.frames = 0;
			}
			totalAvg = 0.0f;
			for (const int root : roots)
			{
				if (nodes[root].shown) totalAvg += nodes[root].shownAvg;
			}
			frames = 0;
		}

	private:
		std::vector<int> m_map;
	};

	struct Snapshot
	{
		Tree cpu, gpu;
		float frameMs = 0.0f, cpuMs = 0.0f, waitMs = 0.0f, gpuMs = 0.0f;
	};

	struct State
	{
		Snapshot live;
		double frameSum = 0.0, cpuSum = 0.0, waitSum = 0.0;
		uint32_t frameCount = 0;
		uint64_t lastGpuFrame = UINT64_MAX;
		double windowStart = 0.0;
		float windowSec = 1.0f;

		uint32_t settleFrames = kSettleFrames;   // 0 보다 크면 로딩 직후. 시작할 때도 뺌
		std::vector<float> history;   // 최근 프레임 시간(ms), 고리 버퍼
		size_t historyNext = 0;
		float averageFps = 0.0f, onePercentLow = 0.0f;

		// 화면 고정
		bool frozen = false;
		Snapshot held;
		std::string heldTitle;
		bool catchSpike = false;
		float spikeMs = 50.0f;
		bool waitingGpu = false;     // 끊긴 프레임의 GPU 결과를 기다리는 중
		uint64_t spikeFrame = 0;
		std::array<float, kGraphFrames> heldGraph = {};

		RHI::VideoMemoryInfo memory;
		bool memoryValid = false;
		std::vector<RHI::RenderTextureInfo> textures;
	};

	State& S()
	{
		static State state;
		return state;
	}

	std::array<float, kGraphFrames> RecentFrames(const State& s)
	{
		std::array<float, kGraphFrames> out = {};
		const size_t count = (std::min)(s.history.size(), kGraphFrames);
		for (size_t i = 0; i < count; ++i)
		{
			const size_t index = (s.historyNext + s.history.size() - count + i) % s.history.size();
			out[kGraphFrames - count + i] = s.history[index];
		}
		return out;
	}

	void UpdateHistory(State& s, float frameMs)
	{
		if (s.history.size() < kLowFrames)
		{
			s.history.push_back(frameMs);
			s.historyNext = s.history.size() % kLowFrames;
		}
		else
		{
			s.history[s.historyNext] = frameMs;
			s.historyNext = (s.historyNext + 1) % kLowFrames;
		}
	}

	// 가장 느린 1% 프레임(적어도 하나)의 평균 시간을 FPS 로 바꾼 값
	float OnePercentLow(const std::vector<float>& history)
	{
		if (history.empty()) return 0.0f;
		std::vector<float> sorted = history;
		const size_t count = (std::max)(sorted.size() / 100, size_t{ 1 });
		std::nth_element(sorted.begin(), sorted.begin() + (count - 1), sorted.end(), std::greater<float>());
		double sum = 0.0;
		for (size_t i = 0; i < count; ++i) sum += sorted[i];
		return sum > 0.0 ? static_cast<float>(count * 1000.0 / sum) : 0.0f;
	}

	void RefreshResources(State& s, Engine& engine)
	{
		s.memoryValid = engine.GetDevice().QueryVideoMemory(s.memory);
		engine.GetDevice().ListRenderTextures(s.textures);
		std::sort(s.textures.begin(), s.textures.end(), [](const auto& a, const auto& b) { return a.bytes > b.bytes; });
	}

	void Collect(Engine& engine)
	{
		State& s = S();
		if (s.settleFrames > 0)
		{
			--s.settleFrames;
			return;
		}
		// 직전 프레임의 값. dt 와 CPU 구간은 같은 프레임의 것
		const float frameMs = engine.GetTime().GetRawDeltaTime() * 1000.0f;
		UpdateHistory(s, frameMs);
		if (Profiler::IsEnabled())
		{
			s.frameSum += frameMs;
			s.cpuSum += Profiler::GetCpuFrameMs();
			s.waitSum += Profiler::GetCpuWaitMs();
			++s.frameCount;
			s.live.cpu.AddFrame(Profiler::GetCpuSamples());

			const uint64_t gpuFrame = Profiler::GetGpuFrameNumber();
			if (gpuFrame != s.lastGpuFrame && !Profiler::GetGpuSamples().empty())
			{
				s.lastGpuFrame = gpuFrame;
				s.live.gpu.AddFrame(Profiler::GetGpuSamples());
				if (s.waitingGpu && gpuFrame >= s.spikeFrame)
				{
					s.waitingGpu = false;
					if (gpuFrame == s.spikeFrame)
					{
						s.held.gpu.AddFrame(Profiler::GetGpuSamples());
						s.held.gpu.Commit();
						s.held.gpuMs = Profiler::GetGpuFrameMs();
					}
					else
					{
						s.heldTitle += "   (GPU result was dropped)";
					}
				}
			}
			if (s.catchSpike && !s.frozen && frameMs > s.spikeMs)
			{
				s.frozen = true;
				s.catchSpike = false;   // 한 번 잡으면 끔. 다시 켜면 다음 것을 잡음
				s.held = Snapshot{};
				s.held.cpu.AddFrame(Profiler::GetCpuSamples());
				s.held.cpu.Commit();
				s.held.frameMs = frameMs;
				s.held.cpuMs = Profiler::GetCpuFrameMs();
				s.held.waitMs = Profiler::GetCpuWaitMs();
				s.heldGraph = RecentFrames(s);
				s.spikeFrame = Profiler::GetCpuFrameNumber();
				s.waitingGpu = true;
				s.heldTitle = std::format("FROZEN: spike {:.1f} ms (one frame)", frameMs);
			}
		}

		const double now = ImGui::GetTime();
		if (now - s.windowStart < s.windowSec) return;
		s.windowStart = now;
		if (s.frameCount > 0)
		{
			s.live.frameMs = static_cast<float>(s.frameSum / s.frameCount);
			s.live.cpuMs = static_cast<float>(s.cpuSum / s.frameCount);
			s.live.waitMs = static_cast<float>(s.waitSum / s.frameCount);
			s.frameSum = s.cpuSum = s.waitSum = 0.0;
			s.frameCount = 0;
		}
		s.live.cpu.Commit();
		s.live.gpu.Commit();
		s.live.gpuMs = s.live.gpu.totalAvg;
		s.averageFps = engine.GetTime().GetFps();
		s.onePercentLow = OnePercentLow(s.history);
		RefreshResources(s, engine);
	}

	// VSync 를 켜면 백버퍼를 처음 쓰는 UIPass 구간이 화면 갱신을 기다리는 시간까지 재는 수가 있음 (D3D11 에서 확인).
	// UI 를 그리는 시간 자체는 아주 짧으므로 이때는 구간 전체를 대기로 봄.
	float GpuDisplayWait(const Snapshot& v, bool vsync)
	{
		if (!vsync) return 0.0f;
		float wait = 0.0f;
		for (const Node& node : v.gpu.nodes)
		{
			if (node.shown && node.name == "UIPass") wait += node.shownAvg;
		}
		return wait;
	}

	// CPU 가 일한 시간과 GPU 시간을 비교함. 둘 다 프레임보다 훨씬 짧으면 VSync 같은 다른 이유로 기다리는 것.
	const char* Bottleneck(const Snapshot& v, bool vsync)
	{
		if (v.frameMs <= 0.0f || v.cpuMs <= 0.0f || v.gpuMs <= 0.0f) return "-";
		const float work = (std::max)(v.cpuMs - v.waitMs, 0.0f);
		const float gpuWork = (std::max)(v.gpuMs - GpuDisplayWait(v, vsync), 0.0f);
		const float busiest = (std::max)(work, gpuWork);
		if (busiest < v.frameMs * 0.8f) return vsync ? "VSync" : "Other wait";
		if (work > gpuWork) return "CPU";
		return v.waitMs > v.frameMs * 0.05f ? "GPU" : "CPU + GPU";
	}

	void DrawNode(const Tree& tree, int index, bool gpu);

	void DrawValues(const std::string& label, bool leaf, bool& open, float avg, float maximum, float total, const Counts* counts, bool dim)
	{
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		if (dim) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_DefaultOpen | (leaf ? ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen : 0);
		open = ImGui::TreeNodeEx(label.c_str(), flags);
		ImGui::TableNextColumn();
		ImGui::Text("%.3f", avg);
		ImGui::TableNextColumn();
		if (maximum >= 0.0f) ImGui::Text("%.3f", maximum);
		ImGui::TableNextColumn();
		const float fraction = total > 0.0f ? std::clamp(avg / total, 0.0f, 1.0f) : 0.0f;
		// 비중 막대: 칸 배경에 그리고 숫자를 얹음
		const ImVec2 at = ImGui::GetCursorScreenPos();
		const float width = ImGui::GetContentRegionAvail().x;
		ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_PlotHistogram);
		color.w = dim ? 0.2f : 0.45f;
		ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + width * fraction, at.y + ImGui::GetTextLineHeight()), ImGui::GetColorU32(color));
		ImGui::Text("%.0f%%", fraction * 100.0f);
		if (counts != nullptr)
		{
			ImGui::TableNextColumn();
			if (counts->indirectDraws > 0) ImGui::Text("%u (%ui)", counts->draws, counts->indirectDraws);
			else ImGui::Text("%u", counts->draws);
			ImGui::TableNextColumn();
			ImGui::Text("%u", counts->pipelineSwitches);
			ImGui::TableNextColumn();
			ImGui::Text("%u", counts->barriers);
		}
		if (dim) ImGui::PopStyleColor();
	}

	void DrawNode(const Tree& tree, int index, bool gpu)
	{
		const Node& node = tree.nodes[index];
		if (!node.shown) return;
		float childSum = 0.0f;
		bool leaf = true;
		for (const int child : node.children)
		{
			if (!tree.nodes[child].shown) continue;
			leaf = false;
			childSum += tree.nodes[child].shownAvg;
		}
		bool open = false;
		DrawValues(node.name, leaf, open, node.shownAvg, node.shownMax, tree.totalAvg, gpu ? &node.shownCounts : nullptr, false);
		if (leaf || !open) return;
		for (const int child : node.children)
		{
			DrawNode(tree, child, gpu);
		}
		// 자식 구간에 들지 않은 시간. GPU 구간은 겹칠 수 있어 자식의 합이 더 크면 0 으로 봄
		const float other = (std::max)(node.shownAvg - childSum, 0.0f);
		if (other > node.shownAvg * 0.01f)
		{
			bool unused = false;
			DrawValues("(other)##" + node.name, true, unused, other, -1.0f, tree.totalAvg, nullptr, true);
		}
		ImGui::TreePop();
	}

	void DrawTree(const char* id, const Tree& tree, bool gpu)
	{
		const int columns = gpu ? 7 : 4;
		if (!ImGui::BeginTable(id, columns, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) return;
		ImGui::TableSetupColumn("pass", ImGuiTableColumnFlags_WidthStretch);
		ImGui::TableSetupColumn("avg ms");
		ImGui::TableSetupColumn("max ms");
		ImGui::TableSetupColumn("share", ImGuiTableColumnFlags_WidthFixed, 80.0f);
		if (gpu)
		{
			ImGui::TableSetupColumn("draws");
			ImGui::TableSetupColumn("PSO");
			ImGui::TableSetupColumn("barriers");
		}
		ImGui::TableHeadersRow();
		for (const int root : tree.roots)
		{
			DrawNode(tree, root, gpu);
		}
		ImGui::EndTable();
	}

	bool BeginPairs(const char* id)
	{
		if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) return false;
		ImGui::TableSetupColumn("name");
		ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
		return true;
	}

	void Pair(const char* name, const std::string& value)
	{
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextDisabled("%s", name);
		ImGui::TableNextColumn();
		ImGui::TextWrapped("%s", value.c_str());
	}

	double PixelShaderPerPixel(const Renderer& renderer, const RHI::PipelineStatsResult& result)
	{
		const double pixels = static_cast<double>(renderer.GetMainRenderWidth()) * renderer.GetMainRenderHeight();
		return pixels > 0.0 ? static_cast<double>(result.psInvocations) / pixels : 0.0;
	}

	bool IsScreenPass(uint32_t pass)
	{
		return pass == Profiler::PipelineStats_GBuffer || pass == Profiler::PipelineStats_Forward;   // 그림자는 아틀라스 크기라 화면 픽셀로 나누지 않음
	}

	void DrawPipelineStats(Engine& engine)
	{
		bool enabled = Profiler::IsPipelineStatsEnabled();
		if (ImGui::Checkbox("Measure (GPU queries, may cost a little)", &enabled))
		{
			Profiler::SetPipelineStatsEnabled(enabled);
		}
		if (!enabled) return;
		RHI::PipelineStatsResult results[Profiler::PipelineStats_Count];
		if (!engine.GetDevice().GetPipelineStatsResults(results))
		{
			ImGui::TextDisabled("waiting for the first result");
			return;
		}
		if (ImGui::BeginTable("pipeline stats", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
		{
			for (const char* title : { "main view", "tris in", "tris drawn", "VS runs", "PS runs", "PS / pixel" })
			{
				ImGui::TableSetupColumn(title);
			}
			ImGui::TableHeadersRow();
			for (uint32_t i = 0; i < Profiler::PipelineStats_Count; ++i)
			{
				const RHI::PipelineStatsResult& r = results[i];
				if (!r.valid) continue;
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(kStatsPassNames[i]);
				for (const uint64_t value : { r.inputTriangles, r.rasterTriangles, r.vsInvocations, r.psInvocations })
				{
					ImGui::TableNextColumn();
					ImGui::Text("%.1fk", static_cast<double>(value) / 1000.0);
				}
				ImGui::TableNextColumn();
				if (IsScreenPass(i)) ImGui::Text("%.2f", PixelShaderPerPixel(engine.GetRenderer(), r));
				else ImGui::TextDisabled("-");
			}
			ImGui::EndTable();
		}
		ImGui::TextDisabled("PS / pixel counts overdraw and small-triangle edge pixels together.");
	}

	bool IsMainGBuffer(const std::string& name)
	{
		// RendererDeferred.cpp 의 이름 규칙: "<뷰>_GB0_…". 메인 뷰는 에디터 "SceneView", 게임 "Game"
		return name.find("_GB") != std::string::npos && (name.starts_with("SceneView") || name.starts_with("Game"));
	}

	void DrawTextureRow(const RHI::RenderTextureInfo& t)
	{
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(t.name.empty() ? "(unnamed)" : t.name.c_str());
		ImGui::TableNextColumn();
		const uint32_t layers = GetArraySize(t.desc);
		if (layers > 1) ImGui::Text("%ux%u x%u", t.desc.width, t.desc.height, layers);
		else ImGui::Text("%ux%u", t.desc.width, t.desc.height);
		ImGui::TableNextColumn();
		ImGui::TextUnformatted(GetFormatName(t.desc.format));
		ImGui::TableNextColumn();
		ImGui::Text("%u", GetBytesPerPixel(t.desc.format));
		ImGui::TableNextColumn();
		ImGui::Text("%.1f", static_cast<double>(t.bytes) / kMB);
	}

	bool BeginTextureTable(const char* id)
	{
		if (!ImGui::BeginTable(id, 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit)) return false;
		ImGui::TableSetupColumn("texture", ImGuiTableColumnFlags_WidthStretch);
		for (const char* title : { "size", "format", "B/px", "MB" }) ImGui::TableSetupColumn(title);
		ImGui::TableHeadersRow();
		return true;
	}

	void SumTextures(const State& s, uint64_t& all, uint64_t& gbuffer, uint32_t& gbufferPixelBytes)
	{
		all = gbuffer = 0;
		gbufferPixelBytes = 0;
		for (const RHI::RenderTextureInfo& t : s.textures)
		{
			all += t.bytes;
			if (!IsMainGBuffer(t.name)) continue;
			gbuffer += t.bytes;
			gbufferPixelBytes += GetBytesPerPixel(t.desc.format);
		}
	}

	void DrawTextures(const State& s)
	{
		uint64_t all = 0, gbuffer = 0;
		uint32_t pixelBytes = 0;
		SumTextures(s, all, gbuffer, pixelBytes);
		ImGui::Text("total %.1f MB in %zu textures   (size x format, driver padding not included)", static_cast<double>(all) / kMB, s.textures.size());
		if (pixelBytes > 0)
		{
			ImGui::Text("main view G-buffer: %.1f MB, %u bytes per pixel", static_cast<double>(gbuffer) / kMB, pixelBytes);
			if (BeginTextureTable("gbuffer"))
			{
				std::vector<const RHI::RenderTextureInfo*> rows;
				for (const RHI::RenderTextureInfo& t : s.textures)
				{
					if (IsMainGBuffer(t.name)) rows.push_back(&t);
				}
				std::sort(rows.begin(), rows.end(), [](const auto* a, const auto* b) { return a->name < b->name; });
				for (const RHI::RenderTextureInfo* t : rows) DrawTextureRow(*t);
				ImGui::EndTable();
			}
			ImGui::TextDisabled("One pixel shader writes all G-buffer targets at once, so time per buffer cannot be measured.");
		}
		if (ImGui::TreeNode("All render textures (largest first)"))
		{
			if (BeginTextureTable("textures"))
			{
				for (const RHI::RenderTextureInfo& t : s.textures) DrawTextureRow(t);
				ImGui::EndTable();
			}
			ImGui::TreePop();
		}
	}

	void DrawCounters(Engine& engine)
	{
		const Renderer& renderer = engine.GetRenderer();
		const Renderer::Stats& t = renderer.GetStats();
		if (!BeginPairs("counters")) return;
		Pair("path", std::format("{}{}{}", t.deferredPath ? "deferred" : "forward", t.ssao ? " + SSAO" : "", t.sss ? " + SSS" : ""));
		Pair("draws", std::format("{} (G-buffer {}, forward opaque {})   shadow {} in {} views ({} off screen)", t.draws, t.gbufferDraws, t.forwardOpaqueDraws, t.shadowDraws, t.shadowViews, t.shadowViewsOffscreen));
		Pair("triangles", std::format("{} (main, GPU-culled batches not included)", t.triangles));
		Pair("culling", std::format("items {}   culled main {} / shadow {}", t.drawItems, t.culled, t.shadowCulled));
		Pair("GPU culling", std::format("{} batches   {} candidates   {} indirect draws", t.gpuCullBatches, t.gpuCullCandidates, t.gpuCullDraws));
		if (t.occlusionCandidates > 0)
		{
			Pair("occlusion", std::format("{} candidates in {} batches   drawn {} + {} late", t.occlusionCandidates, t.occlusionBatches, t.occlusionEarly, t.occlusionLate));
		}
		Pair("instancing", std::format("{} batches / {} items   depth {} / {}", t.instancedBatches, t.instancedItems, t.instancedDepthBatches, t.instancedDepthItems));
		Pair("mesh LOD", std::format("far {} items ({} fading)", t.lodFarItems, t.lodFadeItems));
		Pair("switches", std::format("PSO {}   resource set {}   mesh {}", t.pipelineSwitches, t.resourceSetSwitches, t.meshSwitches));
		Pair("draw list", std::format("{} ({} touched{}{})", t.drawListReused ? "cached" : "rebuilt", t.drawListTouched, t.drawListReused ? "" : ", ", t.drawListReused ? "" : t.drawListRebuildReason));
		Pair("lights", std::format("visible {} / culled {}   cluster refs {} (max {} per cluster, overflow {}, {})", t.lightsVisible, t.lightsCulled, t.clusterLightRefs, t.clusterMaxLights, t.clusterOverflow, t.clusterGpu ? "GPU" : "CPU"));
		if (t.clusterGpu)
		{
			Pair("GPU binning", std::format("tile refs {} (max {} per tile)", t.clusterTileRefs, t.clusterTileMaxLights));
		}
		Pair("frame", std::format("passes {}   barriers {}   markers {}", t.renderPasses, t.barriers, t.events));
		Pair("resources", std::format("PSO {}   meshes {}   materials {}   textures {}   shader reloads {}", renderer.GetPipelineCount(), renderer.GetGpuMeshCount(), renderer.GetGpuMaterialCount(), renderer.GetTextureCount(), t.shaderReloads));
		ImGui::EndTable();
	}
}

namespace StatsPanel
{
	void DrawSummary(Engine& engine)
	{
		Collect(engine);
		State& s = S();
		RHI::Device& device = engine.GetDevice();
		const Renderer& renderer = engine.GetRenderer();
		const Snapshot& v = s.frozen ? s.held : s.live;

		const uint32_t width = renderer.GetMainViewWidth(), height = renderer.GetMainViewHeight();
		const uint32_t renderWidth = renderer.GetMainRenderWidth(), renderHeight = renderer.GetMainRenderHeight();
		std::string header = std::format("{} | {}x{}", device.GetBackendName(), width, height);
		if (renderWidth != width || renderHeight != height)
		{
			header += std::format(" (rendered at {}x{})", renderWidth, renderHeight);
		}
		header += device.IsVSync() ? " | VSync on" : " | VSync off";
		ImGui::TextWrapped("%s", header.c_str());

		ImGui::TextWrapped("%.1f FPS   1%% low %.1f   %.2f ms/frame", s.averageFps, s.onePercentLow, v.frameMs);
		if (Profiler::IsEnabled())
		{
			const float displayWait = GpuDisplayWait(v, device.IsVSync());
			const std::string note = displayWait > 1.0f ? std::format("   (+{:.2f} display wait in UIPass)", displayWait) : "";
			ImGui::TextWrapped("Bottleneck: %s   CPU work %.2f   wait %.2f   GPU %.2f ms%s", Bottleneck(v, device.IsVSync()), (std::max)(v.cpuMs - v.waitMs, 0.0f), v.waitMs, displayWait > 1.0f ? v.gpuMs - displayWait : v.gpuMs, note.c_str());
			if (ImGui::IsItemHovered())
			{
				ImGui::SetTooltip("wait: time the CPU was blocked on the GPU or the display.\nD3D12: fence + Present. D3D11: Present only, the driver may also wait inside other calls.");
			}
		}
		if (s.memoryValid)
		{
			const bool over = s.memory.localUsage > s.memory.localBudget;
			const std::string text = std::format("VRAM {:.0f} / {:.0f} MB budget   system memory used by GPU {:.0f} MB{}", s.memory.localUsage / kMB, s.memory.localBudget / kMB, s.memory.nonLocalUsage / kMB, over ? "   OVER BUDGET" : "");
			if (over) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.35f, 0.3f, 1.0f));
			ImGui::TextWrapped("%s", text.c_str());
			if (over) ImGui::PopStyleColor();
		}

		const std::array<float, kGraphFrames> graph = s.frozen ? s.heldGraph : RecentFrames(s);
		const float peak = *std::max_element(graph.begin(), graph.end());
		const std::string overlay = std::format("last {} frames, max {:.1f} ms", kGraphFrames, peak);
		ImGui::PlotLines("##frames", graph.data(), static_cast<int>(graph.size()), 0, overlay.c_str(), 0.0f, (std::max)(peak * 1.1f, 1.0f), ImVec2(-FLT_MIN, 50.0f));

		if (s.frozen)
		{
			ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%s%s", s.heldTitle.c_str(), s.waitingGpu ? "   (waiting for GPU)" : "");
			ImGui::SameLine();
			if (ImGui::SmallButton("Resume"))
			{
				s.frozen = false;
				s.waitingGpu = false;
			}
		}
		else
		{
			if (ImGui::SmallButton("Freeze"))
			{
				s.held = s.live;
				s.heldGraph = graph;
				s.heldTitle = "FROZEN";
				s.frozen = true;
				s.waitingGpu = false;
			}
			ImGui::SameLine();
			ImGui::Checkbox("Freeze on spike over", &s.catchSpike);
			ImGui::SameLine();
			ImGui::SetNextItemWidth(80.0f);
			ImGui::DragFloat("ms##spike", &s.spikeMs, 1.0f, 5.0f, 1000.0f, "%.0f");
		}
	}

	void DrawDetails(Engine& engine)
	{
		State& s = S();
		const Snapshot& v = s.frozen ? s.held : s.live;
		bool enabled = Profiler::IsEnabled();
		if (ImGui::Checkbox("Profiler", &enabled))
		{
			Profiler::SetEnabled(enabled);
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(120.0f);
		ImGui::SliderFloat("Average window (s)", &s.windowSec, 0.1f, 5.0f, "%.1f");
		if (enabled)
		{
			if (ImGui::TreeNodeEx("GPU passes", ImGuiTreeNodeFlags_DefaultOpen))
			{
				DrawTree("gpu", v.gpu, true);
				ImGui::TreePop();
			}
			if (ImGui::TreeNodeEx("CPU scopes", ImGuiTreeNodeFlags_DefaultOpen))
			{
				DrawTree("cpu", v.cpu, false);
				ImGui::TreePop();
			}
		}
		if (ImGui::TreeNode("Pipeline statistics"))
		{
			DrawPipelineStats(engine);
			ImGui::TreePop();
		}
		if (ImGui::TreeNode("Render target memory"))
		{
			DrawTextures(s);
			ImGui::TreePop();
		}
		if (ImGui::TreeNodeEx("Draws, culling, lights", ImGuiTreeNodeFlags_DefaultOpen))
		{
			DrawCounters(engine);
			ImGui::TreePop();
		}
	}

	void SkipLoading()
	{
		S().settleFrames = kSettleFrames;
	}

	void LogSnapshot(Engine& engine)
	{
		State& s = S();
		RefreshResources(s, engine);
		const Snapshot& v = s.live;
		Log::Info("자동 검증: stat 병목=%s frame=%.3f cpu=%.3f wait=%.3f gpu=%.3f 1%%low=%.1f", Bottleneck(v, engine.GetDevice().IsVSync()), v.frameMs, v.cpuMs, v.waitMs, v.gpuMs, s.onePercentLow);
		const std::vector<Profiler::GpuSample>& samples = Profiler::GetGpuSamples();
		for (const Profiler::GpuSample& g : samples)
		{
			Log::Info("자동 검증: stat gpu| %*s%s %.3f ms parent=%s draws=%u indirect=%u pso=%u barriers=%u", static_cast<int>(g.depth) * 2, "", g.name, g.milliseconds, g.parent >= 0 ? samples[g.parent].name : "-", g.draws, g.indirectDraws, g.pipelineSwitches, g.barriers);
		}
		if (s.memoryValid)
		{
			Log::Info("자동 검증: stat VRAM %.1f / %.1f MB, 시스템 메모리 %.1f MB", s.memory.localUsage / kMB, s.memory.localBudget / kMB, s.memory.nonLocalUsage / kMB);
		}
		uint64_t all = 0, gbuffer = 0;
		uint32_t pixelBytes = 0;
		SumTextures(s, all, gbuffer, pixelBytes);
		Log::Info("자동 검증: stat 렌더 타깃 %zu 개 %.1f MB, 메인 G-buffer %.1f MB, %u B/px", s.textures.size(), all / kMB, gbuffer / kMB, pixelBytes);
		RHI::PipelineStatsResult results[Profiler::PipelineStats_Count];
		if (!Profiler::IsPipelineStatsEnabled() || !engine.GetDevice().GetPipelineStatsResults(results)) return;
		for (uint32_t i = 0; i < Profiler::PipelineStats_Count; ++i)
		{
			const RHI::PipelineStatsResult& r = results[i];
			if (!r.valid) continue;
			Log::Info("자동 검증: stat 파이프라인 %s 입력 %llu 래스터 %llu VS %llu PS %llu PS/px %.3f", kStatsPassNames[i], r.inputTriangles, r.rasterTriangles, r.vsInvocations, r.psInvocations, IsScreenPass(i) ? PixelShaderPerPixel(engine.GetRenderer(), r) : 0.0);
		}
	}
}
