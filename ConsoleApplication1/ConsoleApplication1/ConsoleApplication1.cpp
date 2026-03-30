#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <iostream>
#include <vector>
#include <limits>
#include <clocale>

static thread_local unsigned int tl_seed = 1;

inline void my_srand(unsigned int s)
{
    tl_seed = s ? s : 1;
}

inline int my_rand()
{
    tl_seed = 1103515245u * tl_seed + 12345u;
    return static_cast<int>((tl_seed >> 16) & 0x7fff);
}

#define srand my_srand
#define rand my_rand

struct MarkerContext
{
    int id = 0;
    HANDLE continueEvent = nullptr;
    HANDLE terminateEvent = nullptr;
    HANDLE threadHandle = nullptr;
    bool active = true;
    bool waiting = false;
    std::vector<int> marks;
};

int* g_array = nullptr;
int g_size = 0;
CRITICAL_SECTION g_cs;
HANDLE g_startEvent = nullptr;
HANDLE g_allWaitingEvent = nullptr;
std::vector<MarkerContext> g_ctx;
int g_activeCount = 0;
int g_waitingCount = 0;
int g_markedCount = 0;

void printArray()
{
    EnterCriticalSection(&g_cs);
    std::cout << "Массив: ";
    for (int i = 0; i < g_size; ++i)
    {
        std::cout << g_array[i] << ' ';
    }
    std::cout << "\n";
    LeaveCriticalSection(&g_cs);
}

bool isActiveMarker(int id)
{
    EnterCriticalSection(&g_cs);
    bool ok = id >= 1 && id <= static_cast<int>(g_ctx.size()) && g_ctx[id - 1].active;
    LeaveCriticalSection(&g_cs);
    return ok;
}

DWORD WINAPI MarkerThread(LPVOID param)
{
    MarkerContext* ctx = static_cast<MarkerContext*>(param);

    WaitForSingleObject(g_startEvent, INFINITE);
    srand(static_cast<unsigned int>(ctx->id));

    while (true)
    {
        int index = rand() % g_size;
        int markedNow = 0;

        EnterCriticalSection(&g_cs);
        if (g_array[index] == 0)
        {
            Sleep(5);
            g_array[index] = ctx->id;
            ctx->marks.push_back(index);
            ++g_markedCount;
            Sleep(5);
            LeaveCriticalSection(&g_cs);
            continue;
        }
        markedNow = g_markedCount;
        LeaveCriticalSection(&g_cs);

        EnterCriticalSection(&g_cs);
        std::cout << "Поток " << ctx->id
            << ", помечено элементов: " << markedNow
            << ", невозможно пометить индекс: " << index << "\n";
        LeaveCriticalSection(&g_cs);

        EnterCriticalSection(&g_cs);
        if (!ctx->waiting)
        {
            ctx->waiting = true;
            ++g_waitingCount;
            if (g_waitingCount == g_activeCount && g_activeCount > 0)
            {
                SetEvent(g_allWaitingEvent);
            }
        }
        LeaveCriticalSection(&g_cs);

        HANDLE waits[2] = { ctx->continueEvent, ctx->terminateEvent };
        DWORD wr = WaitForMultipleObjects(2, waits, FALSE, INFINITE);

        if (wr == WAIT_OBJECT_0)
        {
            ResetEvent(ctx->continueEvent);
            EnterCriticalSection(&g_cs);
            if (ctx->waiting)
            {
                ctx->waiting = false;
                --g_waitingCount;
            }
            LeaveCriticalSection(&g_cs);
            continue;
        }

        if (wr == WAIT_OBJECT_0 + 1)
        {
            ResetEvent(ctx->terminateEvent);

            EnterCriticalSection(&g_cs);
            if (ctx->waiting)
            {
                ctx->waiting = false;
                --g_waitingCount;
            }

            for (int pos : ctx->marks)
            {
                g_array[pos] = 0;
                --g_markedCount;
            }
            ctx->marks.clear();
            ctx->active = false;
            --g_activeCount;

            if (g_activeCount > 0 && g_waitingCount == g_activeCount)
            {
                SetEvent(g_allWaitingEvent);
            }
            LeaveCriticalSection(&g_cs);
            return 0;
        }

        return 0;
    }
}

int readPositive(const char* prompt)
{
    int x;
    while (true)
    {
        std::cout << prompt;
        if (std::cin >> x && x > 0)
        {
            return x;
        }
        std::cin.clear();
        std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
        std::cout << "Введите положительное число.\n";
    }
}

int main()
{
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    setlocale(LC_ALL, "");

    g_size = readPositive("Размер массива: ");
    int markerCount = readPositive("Количество потоков marker: ");

    g_array = new int[g_size];
    for (int i = 0; i < g_size; ++i)
    {
        g_array[i] = 0;
    }

    InitializeCriticalSection(&g_cs);

    g_startEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    g_allWaitingEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
    if (!g_startEvent || !g_allWaitingEvent)
    {
        std::cout << "Ошибка создания событий.\n";
        return 1;
    }

    g_ctx.resize(markerCount);
    g_activeCount = markerCount;

    for (int i = 0; i < markerCount; ++i)
    {
        g_ctx[i].id = i + 1;
        g_ctx[i].continueEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);
        g_ctx[i].terminateEvent = CreateEvent(nullptr, TRUE, FALSE, nullptr);

        if (!g_ctx[i].continueEvent || !g_ctx[i].terminateEvent)
        {
            std::cout << "Ошибка создания события потока.\n";
            return 1;
        }

        g_ctx[i].threadHandle = CreateThread(nullptr, 0, MarkerThread, &g_ctx[i], 0, nullptr);
        if (!g_ctx[i].threadHandle)
        {
            std::cout << "Ошибка создания потока.\n";
            return 1;
        }
    }

    SetEvent(g_startEvent);

    while (true)
    {
        EnterCriticalSection(&g_cs);
        int active = g_activeCount;
        LeaveCriticalSection(&g_cs);

        if (active == 0)
        {
            break;
        }

        WaitForSingleObject(g_allWaitingEvent, INFINITE);

        EnterCriticalSection(&g_cs);
        if (g_activeCount == 0)
        {
            LeaveCriticalSection(&g_cs);
            break;
        }
        LeaveCriticalSection(&g_cs);

        printArray();

        int choice = 0;
        while (true)
        {
            std::cout << "Номер потока marker для завершения: ";
            if (!(std::cin >> choice))
            {
                std::cin.clear();
                std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
                std::cout << "Введите число.\n";
                continue;
            }

            if (isActiveMarker(choice))
            {
                break;
            }

            std::cout << "Неверный номер.\n";
        }

        SetEvent(g_ctx[choice - 1].terminateEvent);
        WaitForSingleObject(g_ctx[choice - 1].threadHandle, INFINITE);

        printArray();

        EnterCriticalSection(&g_cs);
        if (g_activeCount > 0)
        {
            for (auto& ctx : g_ctx)
            {
                if (ctx.active)
                {
                    SetEvent(ctx.continueEvent);
                }
            }
            ResetEvent(g_allWaitingEvent);
        }
        LeaveCriticalSection(&g_cs);
    }

    for (auto& ctx : g_ctx)
    {
        if (ctx.threadHandle)
        {
            CloseHandle(ctx.threadHandle);
        }
        if (ctx.continueEvent)
        {
            CloseHandle(ctx.continueEvent);
        }
        if (ctx.terminateEvent)
        {
            CloseHandle(ctx.terminateEvent);
        }
    }

    if (g_startEvent)
    {
        CloseHandle(g_startEvent);
    }
    if (g_allWaitingEvent)
    {
        CloseHandle(g_allWaitingEvent);
    }

    DeleteCriticalSection(&g_cs);
    delete[] g_array;

    return 0;
}