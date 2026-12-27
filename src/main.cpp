#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"

#include <SDL3/SDL.h>

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

// ===========================================================================
// 待办事项数据
// ===========================================================================

namespace
{

constexpr int kTodoTextMax = 256;                  // 单条待办文本上限

// 数据文件放在系统用户偏好目录，不依赖工作目录（不同启动方式下工作目录可能不可写）
std::string g_todo_path = "todos.txt";

void InitTodoPath()
{
    char* pref = SDL_GetPrefPath("todoapp", "todoapp");
    if (!pref)
        return;

    g_todo_path = pref;
    g_todo_path += "todos.txt";
    SDL_free(pref);
}

struct TodoItem
{
    bool done = false;
    char text[kTodoTextMax] = {};
};

struct TodoApp
{
    std::vector<TodoItem> items;
    char input[kTodoTextMax] = {};
    char edit_buffer[kTodoTextMax] = {};
    int  editing_index = -1;  // 正在编辑的项，-1 表示没有
    int  filter = 0;          // 0=全部 1=未完成 2=已完成
    bool dirty = false;       // 有改动，帧末写入文件
    bool focus_input = true;  // 请求把键盘焦点交给新增输入框
    bool focus_editor = false;
};

// 去掉首尾空白后拷贝到 dst，返回 false 表示内容为空
bool TrimCopy(char* dst, size_t dst_size, const char* src)
{
    while (*src == ' ' || *src == '\t')
        ++src;

    size_t length = strlen(src);
    while (length > 0 && (src[length - 1] == ' ' || src[length - 1] == '\t'))
        --length;

    if (length == 0)
    {
        dst[0] = '\0';
        return false;
    }

    if (length >= dst_size)
        length = dst_size - 1;

    memcpy(dst, src, length);
    dst[length] = '\0';
    return true;
}

// 一行一条：<0|1>\t<文本>\n
void SaveTodos(const TodoApp& app)
{
    SDL_IOStream* stream = SDL_IOFromFile(g_todo_path.c_str(), "w");
    if (!stream)
        return;

    for (const TodoItem& item : app.items)
        SDL_IOprintf(stream, "%d\t%s\n", item.done ? 1 : 0, item.text);

    SDL_CloseIO(stream);
}

void LoadTodos(TodoApp& app)
{
    size_t size = 0;
    char* data = static_cast<char*>(SDL_LoadFile(g_todo_path.c_str(), &size));
    if (!data)
        return;

    const char* cursor = data;
    const char* data_end = data + size;
    while (cursor < data_end)
    {
        const char* line_end = cursor;
        while (line_end < data_end && *line_end != '\n')
            ++line_end;

        size_t line_length = size_t(line_end - cursor);
        if (line_length > 0 && cursor[line_length - 1] == '\r')
            --line_length;

        const char* tab = static_cast<const char*>(memchr(cursor, '\t', line_length));
        if (tab)
        {
            TodoItem item;
            item.done = (*cursor == '1');

            size_t text_length = line_length - size_t(tab - cursor) - 1;
            if (text_length >= size_t(kTodoTextMax))
                text_length = size_t(kTodoTextMax) - 1;
            memcpy(item.text, tab + 1, text_length);
            item.text[text_length] = '\0';

            if (item.text[0] != '\0')
                app.items.push_back(item);
        }

        cursor = line_end + 1;
    }

    SDL_free(data);
}

void AddTodoFromInput(TodoApp& app)
{
    TodoItem item;
    if (!TrimCopy(item.text, kTodoTextMax, app.input))
        return; // 空内容忽略

    app.items.push_back(item);
    app.input[0] = '\0';
    app.dirty = true;
    app.focus_input = true; // 连续录入
}

// ===========================================================================
// 界面
// ===========================================================================

void DrawTodoApp(TodoApp& app)
{
    ImGuiStyle& style = ImGui::GetStyle();

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    const ImGuiWindowFlags window_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 16.0f));
    ImGui::Begin("##todo_app", nullptr, window_flags);
    ImGui::PopStyleVar(3);

    int active_count = 0;
    int finished_count = 0;
    for (const TodoItem& item : app.items)
    {
        if (item.done)
            ++finished_count;
        else
            ++active_count;
    }

    // 标题与统计
    ImGui::TextUnformatted("待办事项");
    ImGui::SameLine();
    ImGui::TextDisabled("共 %d 项 · 未完成 %d · 已完成 %d",
                        int(app.items.size()), active_count, finished_count);

    ImGui::Spacing();

    // 新增任务
    const float add_width = ImGui::CalcTextSize("添加").x + style.FramePadding.x * 2.0f;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - add_width - style.ItemSpacing.x);
    if (app.focus_input)
    {
        ImGui::SetKeyboardFocusHere();
        app.focus_input = false;
    }
    const bool submitted = ImGui::InputTextWithHint(
        "##new_todo", "输入待办内容，回车添加",
        app.input, IM_ARRAYSIZE(app.input),
        ImGuiInputTextFlags_EnterReturnsTrue);

    ImGui::SameLine();
    const bool add_clicked = ImGui::Button("添加", ImVec2(add_width, 0.0f));
    if (submitted || add_clicked)
        AddTodoFromInput(app);

    ImGui::Spacing();

    // 过滤器 + 清除已完成
    static const char* kFilterNames[] = { "全部", "未完成", "已完成" };
    for (int i = 0; i < IM_ARRAYSIZE(kFilterNames); ++i)
    {
        if (i > 0)
            ImGui::SameLine();

        const bool selected = (app.filter == i);
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        if (ImGui::Button(kFilterNames[i]))
            app.filter = i;
        if (selected)
            ImGui::PopStyleColor();
    }

    const char* clear_label = "清除已完成";
    const float clear_width = ImGui::CalcTextSize(clear_label).x + style.FramePadding.x * 2.0f;
    float clear_x = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - clear_width;
    if (clear_x < ImGui::GetCursorPosX())
        clear_x = ImGui::GetCursorPosX(); // 窗口太窄时不往回退
    ImGui::SameLine(clear_x);
    ImGui::BeginDisabled(finished_count == 0);
    if (ImGui::Button(clear_label))
    {
        for (size_t i = app.items.size(); i-- > 0;)
        {
            if (app.items[i].done)
                app.items.erase(app.items.begin() + i);
        }
        app.editing_index = -1;
        app.dirty = true;
    }
    ImGui::EndDisabled();

    ImGui::Separator();

    // 任务列表：预留底部提示行的高度，避免提示被挤到窗口外
    const float footer_height = ImGui::GetTextLineHeightWithSpacing();
    ImGui::BeginChild("##todo_list", ImVec2(0.0f, -footer_height), ImGuiChildFlags_None);

    int visible_count = 0;
    int removed_index = -1;

    for (int i = 0; i < int(app.items.size()); ++i)
    {
        TodoItem& item = app.items[i];
        if (app.filter == 1 && item.done)
            continue;
        if (app.filter == 2 && !item.done)
            continue;
        ++visible_count;

        ImGui::PushID(i);

        if (ImGui::Checkbox("##done", &item.done))
            app.dirty = true;
        ImGui::SameLine();

        const float remove_width = ImGui::CalcTextSize("删除").x + style.FramePadding.x * 2.0f;

        if (app.editing_index == i)
        {
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - remove_width - style.ItemSpacing.x);
            if (app.focus_editor)
            {
                ImGui::SetKeyboardFocusHere();
                app.focus_editor = false;
            }

            const bool confirmed = ImGui::InputText(
                "##edit", app.edit_buffer, IM_ARRAYSIZE(app.edit_buffer),
                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
            const bool canceled = ImGui::IsKeyPressed(ImGuiKey_Escape);
            const bool lost_focus = ImGui::IsItemDeactivated();

            if (canceled)
            {
                app.editing_index = -1; // Esc：放弃修改
            }
            else if (confirmed || lost_focus)
            {
                app.editing_index = -1;
                if (!TrimCopy(item.text, kTodoTextMax, app.edit_buffer))
                    removed_index = i; // 清空内容视为删除
                else
                    app.dirty = true;
            }
        }
        else
        {
            if (item.done)
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextUnformatted(item.text);
            if (item.done)
                ImGui::PopStyleColor();

            // 已完成加删除线
            if (item.done)
            {
                const ImVec2 text_min = ImGui::GetItemRectMin();
                const ImVec2 text_max = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddLine(
                    ImVec2(text_min.x, (text_min.y + text_max.y) * 0.5f),
                    ImVec2(text_max.x, (text_min.y + text_max.y) * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_TextDisabled));
            }

            // 双击文本进入编辑
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                app.editing_index = i;
                snprintf(app.edit_buffer, IM_ARRAYSIZE(app.edit_buffer), "%s", item.text);
                app.focus_editor = true;
            }
        }

        float remove_x = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - remove_width;
        if (remove_x < ImGui::GetCursorPosX())
            remove_x = ImGui::GetCursorPosX(); // 窗口太窄时紧跟在文本后面
        ImGui::SameLine(remove_x);
        if (ImGui::Button("删除"))
            removed_index = i;

        ImGui::PopID();

        if (app.editing_index != i)
            ImGui::Spacing();
    }

    if (removed_index >= 0)
    {
        app.items.erase(app.items.begin() + removed_index);
        app.editing_index = -1;
        app.dirty = true;
    }

    if (visible_count == 0)
    {
        ImGui::TextDisabled(app.items.empty() ? "还没有任务，先添加一条吧。"
                                              : "当前过滤条件下没有任务。");
    }

    ImGui::EndChild();

    // 底部提示
    ImGui::TextDisabled("双击任务文本可编辑 · 回车确认 · Esc 取消");

    if (app.dirty)
    {
        SaveTodos(app);
        app.dirty = false;
    }

    ImGui::End();
}

// 加载中文字体，保证界面文本不是方块
void LoadUiFont()
{
    ImGuiIO& io = ImGui::GetIO();

    const char* candidates[] = {
        "C:/Windows/Fonts/msyh.ttc",   // 微软雅黑
        "C:/Windows/Fonts/msyhl.ttc",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/simsun.ttc",
    };

    for (const char* path : candidates)
    {
        size_t probe_size = 0;
        void* probe = SDL_LoadFile(path, &probe_size);
        if (!probe)
            continue;
        SDL_free(probe); // 只探测是否存在，实际读取交给 ImGui

        ImFontConfig config;
        config.FontNo = 0; // .ttc 取第一个字体
        config.OversampleH = 2;
        if (ImFont* font = io.Fonts->AddFontFromFileTTF(
                path, 18.0f, &config,
                io.Fonts->GetGlyphRangesChineseSimplifiedCommon()))
        {
            io.FontDefault = font;
        }
        return;
    }
}

} // namespace

// ===========================================================================
// 入口
// ===========================================================================

int main(int, char**)
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        printf("Error: SDL_Init(): %s\n", SDL_GetError());
        return 1;
    }

    float main_scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());

    // 点击未激活的窗口时直接响应，不必先点一次激活
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");

    SDL_WindowFlags window_flags =
        SDL_WINDOW_RESIZABLE |
        SDL_WINDOW_HIDDEN |
        SDL_WINDOW_HIGH_PIXEL_DENSITY;

    SDL_Window* window = SDL_CreateWindow(
        "待办事项 - Dear ImGui + SDL3 GPU",
        (int)(1280 * main_scale),
        (int)(800 * main_scale),
        window_flags
    );

    if (!window)
    {
        printf("Error: SDL_CreateWindow(): %s\n", SDL_GetError());
        return 1;
    }

    SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    SDL_ShowWindow(window);

    SDL_GPUDevice* gpu_device = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_SPIRV |
        SDL_GPU_SHADERFORMAT_DXIL |
        SDL_GPU_SHADERFORMAT_MSL |
        SDL_GPU_SHADERFORMAT_METALLIB,
        true,
        nullptr
    );

    if (!gpu_device)
    {
        printf("Error: SDL_CreateGPUDevice(): %s\n", SDL_GetError());
        return 1;
    }

    if (!SDL_ClaimWindowForGPUDevice(gpu_device, window))
    {
        printf("Error: SDL_ClaimWindowForGPUDevice(): %s\n", SDL_GetError());
        return 1;
    }

    SDL_SetGPUSwapchainParameters(
        gpu_device,
        window,
        SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
        SDL_GPU_PRESENTMODE_VSYNC
    );

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    ImGui::StyleColorsDark();

    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(main_scale);
    style.FontScaleDpi = main_scale;
    io.ConfigDpiScaleFonts = true;
    io.ConfigDpiScaleViewports = true;

    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
    {
        style.WindowRounding = 0.0f;
        style.Colors[ImGuiCol_WindowBg].w = 1.0f;
    }

    LoadUiFont();

    ImGui_ImplSDL3_InitForSDLGPU(window);

    ImGui_ImplSDLGPU3_InitInfo init_info = {};
    init_info.Device = gpu_device;
    init_info.ColorTargetFormat =
        SDL_GetGPUSwapchainTextureFormat(gpu_device, window);
    init_info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    init_info.SwapchainComposition = SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
    init_info.PresentMode = SDL_GPU_PRESENTMODE_VSYNC;
    ImGui_ImplSDLGPU3_Init(&init_info);

    TodoApp app;
    InitTodoPath();
    LoadTodos(app);
    printf("Todo data file: %s\n", g_todo_path.c_str());

    const ImVec4 clear_color = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);

    bool done = false;
    while (!done)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            ImGui_ImplSDL3_ProcessEvent(&event);

            if (event.type == SDL_EVENT_QUIT)
                done = true;

            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                event.window.windowID == SDL_GetWindowID(window))
                done = true;
        }

        if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)
        {
            SDL_Delay(10);
            continue;
        }

        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        DrawTodoApp(app);

        ImGui::Render();
        ImDrawData* draw_data = ImGui::GetDrawData();

        const bool is_minimized =
            draw_data->DisplaySize.x <= 0.0f ||
            draw_data->DisplaySize.y <= 0.0f;

        SDL_GPUCommandBuffer* command_buffer =
            SDL_AcquireGPUCommandBuffer(gpu_device);

        SDL_GPUTexture* swapchain_texture = nullptr;
        SDL_WaitAndAcquireGPUSwapchainTexture(
            command_buffer,
            window,
            &swapchain_texture,
            nullptr,
            nullptr
        );

        if (swapchain_texture && !is_minimized)
        {
            // 必须在开始 Render Pass 前调用，用于上传顶点/索引缓冲。
            ImGui_ImplSDLGPU3_PrepareDrawData(draw_data, command_buffer);

            SDL_GPUColorTargetInfo target_info = {};
            target_info.texture = swapchain_texture;
            target_info.clear_color = SDL_FColor{
                clear_color.x,
                clear_color.y,
                clear_color.z,
                clear_color.w
            };
            target_info.load_op = SDL_GPU_LOADOP_CLEAR;
            target_info.store_op = SDL_GPU_STOREOP_STORE;
            target_info.mip_level = 0;
            target_info.layer_or_depth_plane = 0;
            target_info.cycle = false;

            SDL_GPURenderPass* render_pass =
                SDL_BeginGPURenderPass(
                    command_buffer,
                    &target_info,
                    1,
                    nullptr
                );

            ImGui_ImplSDLGPU3_RenderDrawData(
                draw_data,
                command_buffer,
                render_pass
            );

            SDL_EndGPURenderPass(render_pass);
        }

        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable)
        {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();
        }

        SDL_SubmitGPUCommandBuffer(command_buffer);
    }

    SDL_WaitForGPUIdle(gpu_device);

    ImGui_ImplSDL3_Shutdown();
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui::DestroyContext();

    SDL_ReleaseWindowFromGPUDevice(gpu_device, window);
    SDL_DestroyGPUDevice(gpu_device);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}
