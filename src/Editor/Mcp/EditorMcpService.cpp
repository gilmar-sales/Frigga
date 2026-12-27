#include "EditorMcpService.hpp"

#include "Editor/Diagnostics/ImageFile.hpp"
#include "Editor/Diagnostics/JsonText.hpp"
#include "Editor/Diagnostics/TraceReport.hpp"

#include <Freya/Advanced.hpp>
#include <Frigga/Asset/AssetManifest.hpp>
#include <Frigga/Asset/AssetCooker.hpp>
#include <Frigga/Input/InputMapIO.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include <simdjson.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <format>
#include <fstream>
#include <limits>
#include <optional>
#include <random>
#include <ranges>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

#if defined(_WIN32)
#    ifndef NOMINMAX
#        define NOMINMAX
#    endif
#    include <winsock2.h>
#    include <ws2tcpip.h>
#else
#    include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#    include <netinet/in.h>
#include <poll.h>
#    include <sys/socket.h>
#    include <unistd.h>
#endif

namespace
{
using Socket = std::intptr_t;

constexpr Socket InvalidSocket = -1;

void CloseSocket(Socket socket)
{
    if(socket == InvalidSocket)
    {
        return;
    }
#if defined(_WIN32)
    ::closesocket(static_cast<SOCKET>(socket));
#else
    ::close(static_cast<int>(socket));
#endif
}

bool SetNonBlocking(Socket socket)
{
#if defined(_WIN32)
    u_long mode = 1;
    return ::ioctlsocket(static_cast<SOCKET>(socket), FIONBIO, &mode) == 0;
#else
    const auto flags = ::fcntl(static_cast<int>(socket), F_GETFL, 0);
    return flags >= 0 && ::fcntl(static_cast<int>(socket), F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

bool WouldBlock()
{
#if defined(_WIN32)
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

bool WaitForSocket(Socket socket, bool writing, const std::atomic<bool> &running)
{
    while(running)
    {
#if defined(_WIN32)
        fd_set ready;
        FD_ZERO(&ready);
        FD_SET(static_cast<SOCKET>(socket), &ready);
        timeval timeout{0, 50000};
        const int result =
            ::select(0, writing ? nullptr : &ready, writing ? &ready : nullptr, nullptr, &timeout);
#else
        pollfd ready{static_cast<int>(socket), static_cast<short>(writing ? POLLOUT : POLLIN), 0};
        const int result = ::poll(&ready, 1, 50);
#endif
        if(result != 0)
        {
            if(result < 0 && WouldBlock()) continue;
            return result > 0 && running;
        }
    }
    return false;
}

using diagnostics::JsonEscape;

std::string Field(std::string_view json, std::string_view name)
{
    const std::string needle = "\"" + std::string(name) + "\"";
    const auto key = json.find(needle);
    if(key == std::string_view::npos)
    {
        return {};
    }
    auto cursor = json.find(':', key + needle.size());
    if(cursor == std::string_view::npos)
    {
        return {};
    }
    cursor = json.find('"', cursor + 1);
    if(cursor == std::string_view::npos)
    {
        return {};
    }
    ++cursor;
    std::string value;
    bool escaped = false;
    for(; cursor < json.size(); ++cursor)
    {
        const char ch = json[cursor];
        if(escaped)
        {
            value += ch;
            escaped = false;
        }
        else if(ch == '\\')
        {
            escaped = true;
        }
        else if(ch == '"')
        {
            break;
        }
        else
        {
            value += ch;
        }
    }
    return value;
}

bool BoolField(std::string_view json, std::string_view name)
{
    const std::string needle = "\"" + std::string(name) + "\"";
    const auto key = json.find(needle);
    if(key == std::string_view::npos)
    {
        return false;
    }
    const auto cursor = json.find(':', key + needle.size());
    return cursor != std::string_view::npos &&
           json.substr(cursor + 1).find("true") < json.substr(cursor + 1).find_first_of(",}");
}

bool IsPathInside(const std::filesystem::path &root, const std::filesystem::path &candidate)
{
    std::error_code error;
    const auto canonicalRoot = std::filesystem::weakly_canonical(root, error);
    if(error)
    {
        return false;
    }
    const auto canonicalCandidate = std::filesystem::weakly_canonical(candidate, error);
    if(error)
    {
        return false;
    }
    auto rootIt = canonicalRoot.begin();
    auto candidateIt = canonicalCandidate.begin();
    for(; rootIt != canonicalRoot.end() && candidateIt != canonicalCandidate.end();
        ++rootIt, ++candidateIt)
    {
        if(*rootIt != *candidateIt)
        {
            return false;
        }
    }
    return rootIt == canonicalRoot.end();
}

std::string RawObjectField(std::string_view json, std::string_view name)
{
    const auto key = json.find("\"" + std::string(name) + "\"");
    if(key == std::string_view::npos)
    {
        return {};
    }
    auto start = json.find('{', json.find(':', key));
    if(start == std::string_view::npos)
    {
        return {};
    }
    std::size_t depth = 0;
    bool quoted = false;
    bool escaped = false;
    for(std::size_t i = start; i < json.size(); ++i)
    {
        const char ch = json[i];
        if(escaped)
        {
            escaped = false;
            continue;
        }
        if(ch == '\\' && quoted)
        {
            escaped = true;
            continue;
        }
        if(ch == '"')
        {
            quoted = !quoted;
        }
        if(quoted)
        {
            continue;
        }
        if(ch == '{')
            ++depth;
        else if(ch == '}' && --depth == 0)
            return std::string(json.substr(start, i - start + 1));
    }
    return {};
}

std::string IdField(std::string_view json)
{
    const auto key = json.find("\"id\"");
    if(key == std::string_view::npos)
    {
        return "null";
    }
    auto cursor = json.find(':', key);
    if(cursor == std::string_view::npos)
    {
        return "null";
    }
    ++cursor;
    while(cursor < json.size() && std::isspace(static_cast<unsigned char>(json[cursor])))
    {
        ++cursor;
    }
    if(cursor < json.size() && json[cursor] == '"')
    {
        return "\"" + JsonEscape(Field(json.substr(key), "id")) + "\"";
    }
    const auto end = json.find_first_of(",}", cursor);
    return std::string(json.substr(cursor, end == std::string_view::npos ? end : end - cursor));
}

std::string ErrorResult(std::string_view message, std::string_view code = "invalid_request")
{
    return "{\"ok\":false,\"error_code\":\"" + JsonEscape(code) + "\",\"message\":\"" +
           JsonEscape(message) + "\"}";
}

std::string OkResult(std::string_view data = "{}")
{
    return "{\"ok\":true,\"data\":" + std::string(data) + "}";
}

/// Typed access to the "params" object of a request line. Missing or mistyped fields give the
/// fallback.
class RequestParams
{
  public:
    explicit RequestParams(std::string_view request)
    {
        simdjson::dom::element root;
        if(mParser.parse(request.data(), request.size()).get(root) == simdjson::SUCCESS)
        {
            mValid = root["params"].get(mParams) == simdjson::SUCCESS;
        }
    }

    RequestParams(const RequestParams &)            = delete;
    RequestParams &operator=(const RequestParams &) = delete;

    [[nodiscard]] std::uint64_t Unsigned(std::string_view name, std::uint64_t fallback) const
    {
        std::uint64_t value = 0;
        return mValid && mParams[name].get(value) == simdjson::SUCCESS ? value : fallback;
    }

    [[nodiscard]] double Number(std::string_view name, double fallback) const
    {
        double value = 0.0;
        return mValid && mParams[name].get(value) == simdjson::SUCCESS ? value : fallback;
    }

    [[nodiscard]] bool Bool(std::string_view name) const
    {
        bool value = false;
        return mValid && mParams[name].get(value) == simdjson::SUCCESS && value;
    }

    [[nodiscard]] std::string String(std::string_view name) const
    {
        std::string_view value;
        return mValid && mParams[name].get(value) == simdjson::SUCCESS ? std::string(value)
                                                                       : std::string {};
    }

    /// Empty when absent, nullopt when the field has another shape.
    [[nodiscard]] std::optional<std::unordered_map<std::string, float>> Numbers(
        std::string_view name) const
    {
        std::unordered_map<std::string, float> result;
        simdjson::dom::element field;
        if(!mValid || mParams[name].get(field) != simdjson::SUCCESS)
        {
            return result;
        }
        simdjson::dom::object object;
        if(field.get(object) != simdjson::SUCCESS)
        {
            return std::nullopt;
        }
        for(const auto &[key, element] : object)
        {
            double value = 0.0;
            if(element.get(value) != simdjson::SUCCESS)
            {
                return std::nullopt;
            }
            result.emplace(std::string(key), static_cast<float>(value));
        }
        return result;
    }

    /// Empty when absent, nullopt when the field has another shape.
    [[nodiscard]] std::optional<std::unordered_set<std::string>> Strings(
        std::string_view name) const
    {
        std::unordered_set<std::string> result;
        simdjson::dom::element field;
        if(!mValid || mParams[name].get(field) != simdjson::SUCCESS)
        {
            return result;
        }
        simdjson::dom::array array;
        if(field.get(array) != simdjson::SUCCESS)
        {
            return std::nullopt;
        }
        for(const auto element : array)
        {
            std::string_view value;
            if(element.get(value) != simdjson::SUCCESS)
            {
                return std::nullopt;
            }
            result.emplace(value);
        }
        return result;
    }

  private:
    simdjson::dom::parser mParser;
    simdjson::dom::object mParams;
    bool mValid = false;
};

std::string Response(std::string_view id, std::string_view result)
{
    return diagnostics::ToSingleLine("{\"id\":" + std::string(id) +
                                     ",\"result\":" + std::string(result) + "}");
}

std::string ReadLine(Socket socket, const std::atomic<bool> &running)
{
    std::string line;
    char ch = '\0';
    while(running && line.size() < 1024 * 1024)
    {
#if defined(_WIN32)
        const auto count = ::recv(static_cast<SOCKET>(socket), &ch, 1, 0);
#else
        const auto count = ::recv(static_cast<int>(socket), &ch, 1, 0);
#endif
        if(count < 0 && WouldBlock() && WaitForSocket(socket, false, running)) continue;
        if(count <= 0)
        {
            return {};
        }
        if(ch == '\n')
        {
            return line;
        }
        if(ch != '\r')
        {
            line += ch;
        }
    }
    return {};
}

bool SendLine(Socket socket, std::string_view line, const std::atomic<bool> &running)
{
    std::string payload(line);
    payload += '\n';
    std::size_t sent = 0;
    while(running && sent < payload.size())
    {
#if defined(_WIN32)
        const auto count = ::send(static_cast<SOCKET>(socket), payload.data() + sent,
                                  static_cast<int>(payload.size() - sent), 0);
#else
        const auto count = ::send(static_cast<int>(socket), payload.data() + sent,
                                  payload.size() - sent, MSG_NOSIGNAL);
#endif
        if(count < 0 && WouldBlock() && WaitForSocket(socket, true, running)) continue;
        if(count <= 0)
        {
            return false;
        }
        sent += static_cast<std::size_t>(count);
    }
    return sent == payload.size();
}

std::string RandomToken()
{
    std::random_device device;
    std::mt19937_64 generator(device());
    std::ostringstream stream;
    stream << std::hex << generator() << generator();
    return stream.str();
}
} // namespace

EditorMcpService::EditorMcpService(skr::Arc<ProjectSession> session,
                                   skr::Arc<fg::Scene> scene,
                                   skr::Arc<fg::SceneSimulationState> simulation,
                                   skr::Arc<fg::Input> input,
                                   skr::Arc<fra::Renderer> renderer,
                                   skr::Arc<diagnostics::TraceSlot> openTrace,
                                   const skr::Arc<skr::LoggerOptions> &loggerOptions,
                                   skr::Arc<skr::Logger<EditorMcpService>> logger)
    : mSession(std::move(session)),
      mScene(std::move(scene)),
      mSimulation(std::move(simulation)),
      mInput(std::move(input)),
      mRenderer(std::move(renderer)),
      mOpenTrace(std::move(openTrace)),
      mLogger(std::move(logger)),
      mLogs(skr::MakeArc<diagnostics::LogHistory>())
{
    if(loggerOptions)
    {
        loggerOptions->AddSink(mLogs);
    }
    mEndpointFile = std::filesystem::temp_directory_path() / "frigga-editor-mcp.endpoint";
}

EditorMcpService::~EditorMcpService()
{
    Stop();
}

bool EditorMcpService::Start(std::string &error)
{
    if(mRunning.exchange(true))
    {
        return true;
    }
#if defined(_WIN32)
    WSADATA data {};
    if(WSAStartup(MAKEWORD(2, 2), &data) != 0)
    {
        error = "WSAStartup failed";
        mRunning = false;
        return false;
    }
#endif
    const Socket server = static_cast<Socket>(::socket(AF_INET, SOCK_STREAM, 0));
    if(server == InvalidSocket)
    {
        error = "Unable to create MCP socket";
        mRunning = false;
#if defined(_WIN32)
        WSACleanup();
#endif
        return false;
    }
    int reuse = 1;
    ::setsockopt(
#if defined(_WIN32)
        static_cast<SOCKET>(server),
#else
        static_cast<int>(server),
#endif
        SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));

    sockaddr_in address {};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port        = 0;
    if(::bind(
#if defined(_WIN32)
           static_cast<SOCKET>(server),
#else
           static_cast<int>(server),
#endif
           reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0 ||
       ::listen(
#if defined(_WIN32)
           static_cast<SOCKET>(server),
#else
           static_cast<int>(server),
#endif
           1) != 0)
    {
        CloseSocket(server);
        error = "Unable to bind MCP loopback socket";
        mRunning = false;
#if defined(_WIN32)
        WSACleanup();
#endif
        return false;
    }
    socklen_t length = sizeof(address);
    ::getsockname(
#if defined(_WIN32)
        static_cast<SOCKET>(server),
#else
        static_cast<int>(server),
#endif
        reinterpret_cast<sockaddr *>(&address), &length);
    if(!SetNonBlocking(server))
    {
        CloseSocket(server);
        error    = "Unable to make MCP loopback socket nonblocking";
        mRunning = false;
#if defined(_WIN32)
        WSACleanup();
#endif
        return false;
    }
    mToken         = RandomToken();
    std::ofstream endpoint(mEndpointFile, std::ios::trunc);
    endpoint << "{\"host\":\"127.0.0.1\",\"port\":" << ntohs(address.sin_port)
             << ",\"token\":\"" << JsonEscape(mToken) << "\"}\n";
    endpoint.close();
    if(!endpoint)
    {
        error = "Unable to write MCP endpoint file";
        CloseSocket(server);
        Stop();
        return false;
    }
    try
    {
        mNetworkThread = std::thread(&EditorMcpService::NetworkLoop, this, server);
    }
    catch(const std::system_error &ex)
    {
        CloseSocket(server);
        error = ex.what();
        Stop();
        return false;
    }
    return true;
}

void EditorMcpService::Stop()
{
    if(!mRunning.exchange(false))
    {
        return;
    }
    // Resolve queued requests while the network worker exits its bounded waits.
    FailPending("Editor MCP service stopped");
    if(mNetworkThread.joinable())
    {
        mNetworkThread.join();
    }
    std::error_code error;
    std::filesystem::remove(mEndpointFile, error);
#if defined(_WIN32)
    WSACleanup();
#endif
}

void EditorMcpService::NetworkLoop(std::intptr_t server)
{
    while(WaitForSocket(server, false, mRunning))
    {
        sockaddr_in clientAddress {};
#if defined(_WIN32)
        int length = sizeof(clientAddress);
        const Socket client = static_cast<Socket>(::accept(
            static_cast<SOCKET>(server), reinterpret_cast<sockaddr *>(&clientAddress), &length));
#else
        socklen_t length = sizeof(clientAddress);
        const Socket client = static_cast<Socket>(::accept(
            static_cast<int>(server), reinterpret_cast<sockaddr *>(&clientAddress), &length));
#endif
        if(client == InvalidSocket)
        {
            continue;
        }
        if(!SetNonBlocking(client))
        {
            CloseSocket(client);
            continue;
        }
        const auto first = ReadLine(client, mRunning);
        if(first.empty() || Field(first, "token") != mToken)
        {
            SendLine(client, "{\"ok\":false,\"error_code\":\"unauthorized\"}", mRunning);
            CloseSocket(client);
            continue;
        }
        if(!SendLine(client, "{\"ok\":true,\"data\":{\"transport\":\"loopback\"}}", mRunning))
        {
            CloseSocket(client);
            continue;
        }
        while(mRunning)
        {
            const auto line = ReadLine(client, mRunning);
            if(line.empty())
            {
                break;
            }
            auto request      = skr::MakeArc<Request>();
            request->id       = IdField(line);
            request->method   = Field(line, "method");
            request->params   = line;
            auto future       = request->response.get_future();
            {
                std::lock_guard lock(mQueueMutex);
                if(!mRunning)
                {
                    request->response.set_value(
                        "{\"id\":" + request->id + ",\"result\":" +
                        ErrorResult("Editor MCP service stopped", "service_stopped") + "}");
                    break;
                }
                mRequests.push(request);
            }
            while(mRunning &&
                  future.wait_for(std::chrono::milliseconds(50)) != std::future_status::ready)
            {
            }
            if(!mRunning || !SendLine(client, future.get(), mRunning))
            {
                break;
            }
        }
        CloseSocket(client);
    }
    CloseSocket(server);
}

void EditorMcpService::Poll()
{
    std::queue<skr::Arc<Request>> requests;
    {
        std::lock_guard lock(mQueueMutex);
        requests.swap(mRequests);
    }
    while(!requests.empty())
    {
        auto request = std::move(requests.front());
        requests.pop();
        if(request->method == "viewport.capture")
        {
            BeginViewportCapture(request);
            continue;
        }
        if(request->method.starts_with("profiler."))
        {
            mLogger->LogInformation("MCP request {}", request->method);
            mProfilerRequests.push(std::move(request));
            continue;
        }
        request->response.set_value(Dispatch(*request));
    }
    PollProfilerRequests();
}

void EditorMcpService::PollProfilerRequests()
{
    while(!mProfilerRequests.empty())
    {
        const auto &request = mProfilerRequests.front();
        const auto  result  = HandleProfiler(*request);
        if(!result)
        {
            return;
        }
        request->response.set_value(Response(request->id, *result));
        mProfilerRequests.pop();
    }
}

void EditorMcpService::FailPending(std::string_view message)
{
    std::queue<skr::Arc<Request>> requests;
    {
        std::lock_guard lock(mQueueMutex);
        requests.swap(mRequests);
    }
    while(!requests.empty())
    {
        auto request = std::move(requests.front());
        requests.pop();
        request->response.set_value("{\"id\":" + request->id + ",\"result\":" +
                                    ErrorResult(message, "service_stopped") + "}");
    }
}

std::string EditorMcpService::Dispatch(const Request &request)
{
    mLogger->LogInformation("MCP request {}", request.method);
    std::string result;
    if(request.method == "project.inspect")
        result = ProjectInspect();
    else if(request.method == "scene.inspect")
        result = SceneInspect();
    else if(request.method == "input.inspect")
        result = InputInspect();
    else if(request.method == "input.replace")
        result = HandleInputReplace(request.params);
    else if(request.method == "scene.open")
        result = HandleSceneOpen(request.params);
    else if(request.method == "scene.create")
        result = HandleSceneCreate(request.params);
    else if(request.method == "scene.save")
        result = HandleSceneSave();
    else if(request.method == "scene.replace_snapshot")
        result = HandleSceneReplaceSnapshot(request.params);
    else if(request.method == "scene.update_component" || request.method == "scene.delete_entity")
        result = HandleSceneReplaceSnapshot(request.params);
    else if(request.method == "assets.validate")
        result = HandleAssetsValidate();
    else if(request.method == "assets.list")
        result = HandleAssetsList();
    else if(request.method == "assets.cook")
        result = HandleAssetsCook(request.params);
    else if(request.method == "runtime.start")
        result = HandleRuntimeStart(request.params);
    else if(request.method == "runtime.stop" || request.method == "runtime.status")
        result = HandleRuntime(request.method);
    else if(request.method == "editor.invoke")
        result = HandleEditorInvoke(request.params);
    else if(request.method == "modules.list")
        result = HandleModulesList();
    else if(request.method == "modules.create")
        result = HandleModulesCreate(request.params);
    else if(request.method == "modules.build")
        result = HandleModulesBuild(request.params);
    else if(request.method == "modules.reload")
        result = HandleModulesReload();
    else if(request.method == "modules.set_enabled")
        result = HandleModulesSetEnabled(request.params);
    else if(request.method == "logs.recent")
        result = HandleLogsRecent(request.params);
    else if(request.method == "render.stats")
        result = HandleRenderStats(request.params);
    else if(request.method == "render.debug_view")
        result = HandleRenderDebugView(request.params);
    else if(request.method == "input.simulate")
        result = HandleInputSimulate(request.params);
    else
        result = ErrorResult("Unknown Editor MCP method", "method_not_found");
    return Response(request.id, result);
}

std::string EditorMcpService::ProjectInspect() const
{
    const auto root = mSession->GetProjectRoot();
    return OkResult("{\"has_project\":" + std::string(mSession->HasProject() ? "true" : "false") +
                    ",\"project_file\":\"" +
                    JsonEscape(mSession->GetProjectFile()
                                   ? mSession->GetProjectFile()->generic_string()
                                   : "") +
                    "\",\"project_root\":\"" + JsonEscape(root ? root->generic_string() : "") +
                    "\",\"status\":\"" + JsonEscape(mSession->GetStatusMessage()) +
                    "\",\"error\":\"" + JsonEscape(mSession->GetLastError()) + "\"}");
}

std::string EditorMcpService::SceneInspect() const
{
    std::string snapshot;
    if(!mScene->CaptureSnapshot(snapshot))
    {
        return ErrorResult("Unable to capture the active scene", "scene_capture_failed");
    }
    return OkResult("{\"path\":\"" + JsonEscape(mScene->GetPath().generic_string()) +
                    "\",\"snapshot\":" + snapshot + "}");
}

std::string EditorMcpService::InputInspect() const
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    const auto path = *mSession->GetProjectRoot() / "input.json";
    return OkResult("{\"path\":\"" + JsonEscape(path.generic_string()) + "\",\"map\":" +
                    fg::SerializeInputMap(mInput->GetBindings()) + "}");
}

std::string EditorMcpService::HandleInputReplace(std::string_view params)
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    const auto mapJson = RawObjectField(params, "map");
    if(mapJson.empty())
    {
        return ErrorResult("input.replace requires map");
    }

    fg::InputMap map;
    std::string error;
    if(!fg::ParseInputMap(mapJson, map, &error))
    {
        return ErrorResult(error.empty() ? "Unable to parse input map" : error,
                           "input_map_invalid");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"path\":\"" +
                        JsonEscape((*mSession->GetProjectRoot() / "input.json").generic_string()) +
                        "\"}");
    }

    const auto path = *mSession->GetProjectRoot() / "input.json";
    if(!fg::SaveInputMapFile(path, map, &error))
    {
        return ErrorResult(error.empty() ? "Unable to save input.json" : error,
                           "input_save_failed");
    }
    mInput->LoadBindings(map);
    return OkResult("{\"applied\":true,\"path\":\"" + JsonEscape(path.generic_string()) + "\"}");
}

std::string EditorMcpService::HandleSceneOpen(std::string_view params)
{
    const auto path = Field(params, "path");
    if(path.empty())
    {
        return ErrorResult("scene.open requires path");
    }
    const auto root = mSession->GetProjectRoot();
    const auto scenePath = std::filesystem::absolute(path);
    if(!root || !IsPathInside(*root, scenePath))
    {
        return ErrorResult("Scene path must be inside the open project", "path_forbidden");
    }
    if(!mSession->OpenSceneFile(scenePath))
    {
        return ErrorResult(mSession->GetLastError(), "scene_open_failed");
    }
    return OkResult("{\"path\":\"" + JsonEscape(mScene->GetPath().generic_string()) + "\"}");
}

std::string EditorMcpService::HandleSceneCreate(std::string_view params)
{
    const auto name = Field(params, "name");
    if(name.empty())
    {
        return ErrorResult("scene.create requires name");
    }
    if(name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
       name.find("..") != std::string::npos)
    {
        return ErrorResult("Scene name contains a forbidden path segment", "path_forbidden");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"name\":\"" + JsonEscape(name) + "\"}");
    }
    if(!mSession->CreateScene(name, fg::SceneTemplate::D3, true))
    {
        return ErrorResult(mSession->GetLastError(), "scene_create_failed");
    }
    return OkResult("{\"path\":\"" + JsonEscape(mScene->GetPath().generic_string()) + "\"}");
}

std::string EditorMcpService::HandleSceneSave() const
{
    if(mSimulation->IsPlaying())
    {
        // The live scene is the running game's, possibly another file than the one being edited.
        return ErrorResult("Stop play mode before saving the scene", "scene_save_failed");
    }
    if(!mScene->SaveScene())
    {
        return ErrorResult("Unable to save the active scene", "scene_save_failed");
    }
    return OkResult("{\"path\":\"" + JsonEscape(mScene->GetPath().generic_string()) + "\"}");
}

std::string EditorMcpService::HandleSceneReplaceSnapshot(std::string_view params)
{
    const auto snapshot = RawObjectField(params, "snapshot");
    if(snapshot.empty())
    {
        return ErrorResult("scene.replace_snapshot requires snapshot");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true}");
    }
    if(!mScene->RestoreSnapshot(snapshot))
    {
        return ErrorResult("Unable to apply the scene snapshot", "scene_restore_failed");
    }
    return OkResult("{\"applied\":true}");
}

std::string EditorMcpService::HandleAssetsValidate() const
{
    const auto root = mSession->GetResourcesDirectory();
    if(root.empty())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    fg::AssetManifest manifest;
    std::string error;
    if(!manifest.Load(root, &error))
    {
        return ErrorResult(error, "asset_manifest_failed");
    }
    const auto validation = manifest.Validate(root);
    auto list = [](const std::vector<std::string> &items) {
        std::string result = "[";
        for(std::size_t i = 0; i < items.size(); ++i)
        {
            if(i)
                result += ',';
            result += "\"" + JsonEscape(items[i]) + "\"";
        }
        return result + "]";
    };
    return OkResult("{\"valid\":" + std::string(validation.IsValid() ? "true" : "false") +
                    ",\"missing\":" + list(validation.missing) +
                    ",\"changed\":" + list(validation.changed) +
                    ",\"orphaned\":" + list(validation.orphaned) + "}");
}

std::string EditorMcpService::HandleAssetsList() const
{
    const auto root = mSession->GetResourcesDirectory();
    if(root.empty())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    fg::AssetManifest manifest;
    std::string error;
    if(!manifest.Load(root, &error))
    {
        return ErrorResult(error, "asset_manifest_failed");
    }
    std::string records = "[";
    const auto entries = manifest.Records();
    for(std::size_t i = 0; i < entries.size(); ++i)
    {
        if(i)
            records += ',';
        records += "{\"path\":\"" + JsonEscape(entries[i].relativePath) + "\",\"type\":\"" +
                   JsonEscape(entries[i].type) + "\",\"guid\":\"" +
                   JsonEscape(entries[i].guid) + "\"}";
    }
    return OkResult("{\"records\":" + records + "]}");
}

std::string EditorMcpService::HandleAssetsCook(std::string_view params) const
{
    const auto root = mSession->GetProjectRoot();
    if(!root)
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    const auto destination = std::filesystem::absolute(
        Field(params, "destination").empty()
            ? (*root / ".frigga-mcp-cooked")
            : std::filesystem::path(Field(params, "destination")));
    if(!IsPathInside(*root, destination))
    {
        return ErrorResult("Cook destination must be inside the project", "path_forbidden");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"destination\":\"" +
                        JsonEscape(destination.generic_string()) + "\"}");
    }
    const auto result = fg::AssetCooker::Cook(mSession->GetResourcesDirectory(), destination);
    if(!result.ok)
    {
        return ErrorResult(result.error, "asset_cook_failed");
    }
    return OkResult("{\"destination\":\"" + JsonEscape(destination.generic_string()) +
                    "\",\"copied\":" + std::to_string(result.copied.size()) + "}");
}

std::string EditorMcpService::HandleLogsRecent(std::string_view request) const
{
    diagnostics::LogHistory::Query query;
    const RequestParams params(request);
    query.lines = std::clamp<std::size_t>(params.Unsigned("lines", query.lines), 1, 500);
    query.contains = params.String("contains");
    if(const auto name = params.String("level"); !name.empty())
    {
        const auto level = diagnostics::ParseLogLevel(name);
        if(!level)
        {
            return ErrorResult("level must be trace, debug, information, warning, error or fatal");
        }
        query.minLevel = *level;
    }
    return OkResult("{\"status\":\"" + JsonEscape(mSession->GetStatusMessage()) +
                    "\",\"error\":\"" + JsonEscape(mSession->GetLastError()) +
                    "\",\"entries\":" + mLogs->ToJson(query) + "}");
}

std::string EditorMcpService::HandleRenderStats(std::string_view request)
{
    if(!mRenderer)
    {
        return ErrorResult("The renderer is not available", "renderer_unavailable");
    }
    const RequestParams params(request);
    const auto frames = std::clamp<std::size_t>(params.Unsigned("frames", 300), 1,
                                                diagnostics::RenderStatsHistory::kCapacity);

    std::string stages = "[";
    float totalGpuMs   = 0.0f;
    fra::FrameGpuTimingSample timing;
    if(mRenderer->PollFrameGpuTiming(timing) && timing.enabled)
    {
        totalGpuMs       = timing.totalGpuMs;
        const auto count = std::min<std::size_t>(timing.stageCount, timing.stages.size());
        for(std::size_t i = 0; i < count; ++i)
        {
            stages += std::format("{}{{\"name\":\"{}\",\"ms\":{:.3f}}}", i ? "," : "",
                                  JsonEscape(timing.stages[i].name), timing.stages[i].gpuMs);
        }
    }
    stages += ']';

    const auto vsm  = mRenderer->GetVsmSettings();
    const auto cull = mRenderer->GetCpuCullStats();
    return OkResult(std::format(
        "{{\"playing\":{},\"debug_view\":\"{}\",\"shadow_quality\":{},"
        "\"vsm_settings\":{{\"physical_pages\":{},\"resolution_scale\":{:.3f}}},"
        "\"gpu\":{{\"total_ms\":{:.3f},\"stages\":{}}},"
        "\"cpu_culling\":{{\"enabled\":{},\"static_instances\":{},\"visible_instances\":{},"
        "\"blocks\":{},\"visible_blocks\":{},\"cull_ms\":{:.3f},\"build_ms\":{:.3f}}},"
        "\"vsm\":{}}}",
        mSimulation->IsPlaying(), diagnostics::DebugViewName(mRenderer->GetDeferredDebugView()),
        static_cast<int>(mRenderer->GetShadowQuality()), vsm.physicalPages, vsm.resolutionScale,
        totalGpuMs, stages, mRenderer->IsCpuCullingEnabled(), cull.staticInstances,
        cull.visibleInstances, cull.blocks, cull.visibleBlocks, cull.cullMs, cull.buildMs,
        mRenderStats.ToJson(frames, params.Bool("samples"))));
}

std::string EditorMcpService::HandleRenderDebugView(std::string_view request)
{
    if(!mRenderer)
    {
        return ErrorResult("The renderer is not available", "renderer_unavailable");
    }
    const auto previous = mRenderer->GetDeferredDebugView();
    if(const auto name = RequestParams(request).String("view"); !name.empty())
    {
        const auto view = diagnostics::ParseDebugView(name);
        if(!view)
        {
            return ErrorResult("Unknown view; use one of " + diagnostics::DebugViewNamesJson());
        }
        mRenderer->SetDeferredDebugView(*view);
    }
    return OkResult(std::format(
        "{{\"view\":\"{}\",\"previous\":\"{}\",\"available\":{}}}",
        diagnostics::DebugViewName(mRenderer->GetDeferredDebugView()),
        diagnostics::DebugViewName(previous), diagnostics::DebugViewNamesJson()));
}

std::string EditorMcpService::HandleInputSimulate(std::string_view request)
{
    // A game-paused session still reads input, which is how its pause menu is closed.
    if(!mSimulation->IsPlaying() || mSimulation->IsPaused())
    {
        return ErrorResult("input.simulate needs Play mode, not paused", "not_playing");
    }
    const RequestParams params(request);
    const auto axes    = params.Numbers("axes");
    const auto actions = params.Strings("actions");
    const auto frames  = std::min<std::uint64_t>(params.Unsigned("frames", 60), 3600);
    if(!axes || !actions)
    {
        return ErrorResult("axes must map names to numbers and actions must list names");
    }
    const auto &bindings = mInput->GetBindings();
    for(const auto &[name, value] : *axes)
    {
        if(!bindings.axes.contains(name) || !std::isfinite(value))
        {
            return ErrorResult("Unknown axis or invalid value: " + name, "unknown_axis");
        }
    }
    for(const auto &name : *actions)
    {
        if(!bindings.actions.contains(name))
        {
            return ErrorResult("Unknown action: " + name, "unknown_action");
        }
    }
    mInput->Simulate(*axes, *actions, static_cast<std::uint32_t>(frames));
    return OkResult(std::format("{{\"started\":{},\"frames\":{}}}", frames > 0, frames));
}

void EditorMcpService::RecordFrame(float deltaTime)
{
    if(mRenderer)
    {
        mRenderStats.Record(deltaTime, mRenderer->GetVsmStats());
    }
    CompleteViewportCapture();
}

void EditorMcpService::BeginViewportCapture(const skr::Arc<Request> &request)
{
    if(!mRenderer || !fra::Advanced(*mRenderer).RequestViewportCapture())
    {
        request->response.set_value(Response(
            request->id, ErrorResult("No viewport is being rendered", "viewport_unavailable")));
        return;
    }
    // The bridge has one connection and waits for each answer, so captures never overlap.
    mCaptureRequest    = request;
    mCaptureMaxWidth   = static_cast<std::uint32_t>(std::clamp<std::uint64_t>(
        RequestParams(request->params).Unsigned("max_width", 1280), 64, 4096));
    mCaptureFramesLeft = 240;
}

void EditorMcpService::CompleteViewportCapture()
{
    if(!mCaptureRequest)
    {
        return;
    }
    std::string result;
    fra::ViewportCapture capture;
    if(fra::Advanced(*mRenderer).TryConsumeViewportCapture(capture))
    {
        const auto path =
            std::filesystem::temp_directory_path() / "frigga-editor-viewport.ppm";
        const auto written = diagnostics::WritePpm(path, capture.rgba,
                                                   {capture.width, capture.height},
                                                   mCaptureMaxWidth);
        result = written.width == 0
                     ? ErrorResult("Unable to write the capture", "capture_failed")
                     : OkResult(std::format(
                           "{{\"path\":\"{}\",\"width\":{},\"height\":{},"
                           "\"viewport_width\":{},\"viewport_height\":{},\"debug_view\":\"{}\"}}",
                           JsonEscape(path.generic_string()), written.width, written.height,
                           capture.width, capture.height,
                           diagnostics::DebugViewName(mRenderer->GetDeferredDebugView())));
    }
    else if(--mCaptureFramesLeft == 0)
    {
        result = ErrorResult("The viewport stopped rendering", "capture_timeout");
    }
    else
    {
        return;
    }
    const auto request = std::exchange(mCaptureRequest, nullptr);
    request->response.set_value(Response(request->id, result));
}

std::optional<std::string> EditorMcpService::HandleProfiler(const Request &request)
{
    const RequestParams params(request.params);
    const auto name     = params.String("trace");
    const auto recorded = diagnostics::FindRecordedTraces(std::filesystem::current_path());

    // Only traces recorded by the Editor or opened by the user: a client cannot read other files.
    std::filesystem::path path;
    if(name.empty())
    {
        if(mSimulation->IsProfiling())
        {
            return ErrorResult("A trace is being recorded; call runtime.stop to finish it",
                               "recording");
        }
        if(recorded.empty())
        {
            return ErrorResult("No recorded trace; use runtime.start with profile, then "
                               "runtime.stop",
                               "no_trace");
        }
        path = recorded.front();
    }
    else if(mOpenTrace->Path().filename() == name)
    {
        path = mOpenTrace->Path();
    }
    else
    {
        const auto found = std::ranges::find_if(
            recorded, [&](const auto &candidate) { return candidate.filename() == name; });
        if(found == recorded.end())
        {
            return ErrorResult("Unknown trace; profiler.summary lists the available ones",
                               "unknown_trace");
        }
        path = *found;
    }

    // The panel loads a trace as soon as it is recorded: wait for it instead of parsing it twice.
    mOpenTrace->Poll();
    if(mOpenTrace->Loading())
    {
        return std::nullopt;
    }
    mTrace.Poll();
    const auto &slot = mOpenTrace->Path() == path ? *mOpenTrace : mTrace;
    if(slot.Path() != path)
    {
        mTrace.Load(path);
        return std::nullopt;
    }
    if(!slot.Trace())
    {
        return ErrorResult(slot.Error(), "trace_load_failed");
    }

    const auto &trace  = *slot.Trace();
    const auto  prefix = "{\"trace\":\"" + JsonEscape(path.filename().string()) + "\",";
    const auto  count  = [&](std::string_view field, std::uint64_t fallback) {
        return static_cast<std::size_t>(
            std::clamp<std::uint64_t>(params.Unsigned(field, fallback), 1, 100));
    };
    if(request.method == "profiler.summary")
    {
        std::string available;
        for(const auto &candidate : recorded | std::views::take(20))
        {
            available += std::format("{}\"{}\"", available.empty() ? "" : ",",
                                     JsonEscape(candidate.filename().string()));
        }
        return OkResult(prefix + "\"available_traces\":[" + available + "],\"summary\":" +
                        diagnostics::TraceSummaryJson(trace, count("top", 20),
                                                      count("worst_frames", 10)) +
                        "}");
    }
    if(request.method == "profiler.frame")
    {
        diagnostics::TraceFrameQuery query;
        constexpr auto kAbsent = std::numeric_limits<std::uint64_t>::max();
        if(const auto frame = params.Unsigned("frame", kAbsent); frame != kAbsent)
        {
            query.frame = static_cast<std::size_t>(frame);
        }
        query.rank     = static_cast<std::size_t>(params.Unsigned("rank", query.rank));
        query.minMs    = std::max(params.Number("min_ms", query.minMs), 0.0);
        query.maxDepth = std::min<std::size_t>(count("max_depth", query.maxDepth), 32);
        query.top      = count("top", query.top);
        const auto report = diagnostics::TraceFrameJson(trace, query);
        if(!report)
        {
            return ErrorResult(std::format("No such frame; the trace has {} frames",
                                           trace.Frames().size()),
                               "unknown_frame");
        }
        return OkResult(prefix + "\"frame\":" + *report + "}");
    }
    if(request.method == "profiler.scope")
    {
        const auto scope = params.String("name");
        if(scope.empty())
        {
            return ErrorResult("name is required");
        }
        return OkResult(prefix + "\"scope\":" +
                        diagnostics::TraceScopeJson(trace, scope, count("top", 5)) + "}");
    }
    return ErrorResult("Unknown Editor MCP method", "method_not_found");
}

std::string EditorMcpService::HandleRuntimeStart(std::string_view request)
{
    // `profile` applies to this session only; the user's own setting is kept.
    const bool previous = mSimulation->GetProfileOnPlay();
    if(RequestParams(request).Bool("profile"))
    {
        if(mSimulation->IsPlaying() && !mSimulation->IsProfiling())
        {
            return ErrorResult("Already playing without profiling; call runtime.stop first",
                               "already_playing");
        }
        mSimulation->SetProfileOnPlay(true);
    }
    auto result = HandleRuntime("runtime.start");
    mSimulation->SetProfileOnPlay(previous);
    return result;
}

std::string EditorMcpService::HandleRuntime(std::string_view method)
{
    if(method == "runtime.start")
        mSimulation->Play();
    else if(method == "runtime.stop")
        mSimulation->Stop();
    return OkResult("{\"playing\":" + std::string(mSimulation->IsPlaying() ? "true" : "false") +
                    ",\"paused\":" + std::string(mSimulation->IsPaused() ? "true" : "false") +
                    ",\"gamePaused\":" +
                    std::string(mSimulation->IsGamePaused() ? "true" : "false") +
                    ",\"profiling\":" + std::string(mSimulation->IsProfiling() ? "true" : "false") +
                    "}");
}

std::string EditorMcpService::HandleEditorInvoke(std::string_view params)
{
    const auto action = Field(params, "action");
    if(action == "save_scene")
        return HandleSceneSave();
    if(action == "play" || action == "stop")
        return HandleRuntime(action == "play" ? "runtime.start" : "runtime.stop");
    if(action == "validate_assets")
        return HandleAssetsValidate();
    if(action == "build_modules")
        return HandleModulesBuild(params);
    if(action == "reload_modules")
        return HandleModulesReload();
    if(action == "create_module")
        return HandleModulesCreate(params);
    return ErrorResult("Editor action is not allowlisted", "action_forbidden");
}

namespace
{
    const char *ModuleSourceLabel(ModuleSource source)
    {
        switch(source)
        {
        case ModuleSource::User:
            return "user";
        case ModuleSource::Project:
        default:
            return "project";
        }
    }
} // namespace

std::string EditorMcpService::HandleModulesList() const
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }

    const auto &desc = mSession->GetDescriptor();
    std::string modules = "[";
    bool first          = true;
    for(const auto &entry : desc.modules)
    {
        if(!first)
        {
            modules += ',';
        }
        first = false;
        modules += "{\"id\":\"" + JsonEscape(entry.id) + "\",\"target\":\"" +
                   JsonEscape(entry.target) + "\",\"library\":\"" +
                   JsonEscape(entry.libraryRelative) +
                   "\",\"enabled\":" + (entry.enabled ? "true" : "false") + ",\"source\":\"" +
                   ModuleSourceLabel(entry.source) + "\"}";
    }
    modules += ']';
    return OkResult("{\"modules\":" + modules + "}");
}

std::string EditorMcpService::HandleModulesCreate(std::string_view params)
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }

    const auto name = Field(params, "name");
    if(name.empty())
    {
        return ErrorResult("modules.create requires name");
    }
    if(name.find('/') != std::string::npos || name.find('\\') != std::string::npos ||
       name.find("..") != std::string::npos)
    {
        return ErrorResult("Module name contains a forbidden path segment", "path_forbidden");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"name\":\"" + JsonEscape(name) + "\"}");
    }
    if(!mSession->CreateModule(name))
    {
        return ErrorResult(mSession->GetLastError(), "module_create_failed");
    }

    std::string id;
    const auto &desc = mSession->GetDescriptor();
    if(!desc.modules.empty())
    {
        id = desc.modules.back().id;
    }
    return OkResult("{\"id\":\"" + JsonEscape(id) + "\",\"name\":\"" + JsonEscape(name) +
                    "\",\"path\":\"Modules/" + JsonEscape(id) + "\"}");
}

std::string EditorMcpService::HandleModulesBuild(std::string_view params)
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"target\":\"" +
                        JsonEscape(Field(params, "target")) + "\"}");
    }
    if(!mSession->BuildModule(Field(params, "target")))
    {
        return ErrorResult(mSession->GetLastError(), "module_build_failed");
    }
    return OkResult("{\"started\":true,\"target\":\"" + JsonEscape(Field(params, "target")) +
                    "\",\"status\":\"" + JsonEscape(mSession->GetStatusMessage()) + "\"}");
}

std::string EditorMcpService::HandleModulesReload()
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    if(!mSession->ReloadModule())
    {
        return ErrorResult(mSession->GetLastError().empty()
                               ? "Unable to reload modules"
                               : mSession->GetLastError(),
                           "module_reload_failed");
    }
    return OkResult("{\"reloaded\":true,\"status\":\"" +
                    JsonEscape(mSession->GetStatusMessage()) + "\"}");
}

std::string EditorMcpService::HandleModulesSetEnabled(std::string_view params)
{
    if(!mSession->HasProject())
    {
        return ErrorResult("No project is open", "project_not_open");
    }
    const auto id = Field(params, "id");
    if(id.empty())
    {
        return ErrorResult("modules.set_enabled requires id");
    }
    const bool enabled = BoolField(params, "enabled");
    // Absent "enabled" parses as false via BoolField; require the key explicitly.
    if(params.find("\"enabled\"") == std::string_view::npos)
    {
        return ErrorResult("modules.set_enabled requires enabled");
    }
    if(BoolField(params, "dry_run"))
    {
        return OkResult("{\"dry_run\":true,\"id\":\"" + JsonEscape(id) +
                        "\",\"enabled\":" + (enabled ? "true" : "false") + "}");
    }
    if(!mSession->SetModuleEnabled(id, enabled))
    {
        return ErrorResult(mSession->GetLastError(), "module_set_enabled_failed");
    }
    return OkResult("{\"id\":\"" + JsonEscape(id) +
                    "\",\"enabled\":" + (enabled ? "true" : "false") + "}");
}
