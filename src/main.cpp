// <atomic> — «неделимые» переменные: потоки видят актуальное значение,
// можно безопасно писать из одного потока и читать из другого.
#include <atomic>
#include <csignal>
#include <cstdio>
#include <iostream>
#include <memory>

#include "config/config.h"
#include "net/server.h"
#include "pool/thread_pool.h"
#include "storage/global_mutex_storage.h"
#include "storage/sharded_storage.h"

// Флаг «пора завершаться». Обработчик сигнала не может получать аргументы,
// поэтому связь с main только через глобальную переменную.
static std::atomic<bool> g_stop(false);

// Вызывается системой при Ctrl+C (SIGINT) или kill (SIGTERM).
static void on_stop_signal(int) { g_stop = true; }

static void install_signal_handlers() {
    struct sigaction sa = {};  // обнуляем: заполняем только нужные поля
    sa.sa_handler = on_stop_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, 0);   // Ctrl+C
    sigaction(SIGTERM, &sa, 0);  // kill
}

int main(int argc, char** argv) {
    const config::ParseResult parsed = config::parse(argc, argv);

    if (parsed.status == config::ParseStatus::HelpRequested) {
        std::cout << config::usage();
        return 0;
    }
    if (parsed.status == config::ParseStatus::Error) {
        std::cerr << parsed.error << "\n\n" << config::usage();
        return 1;
    }

    const config::Config& cfg = parsed.config;

    // запись в сокет, который клиент уже закрыл, не должна убивать сервер
    if (std::signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        std::perror("signal(SIGPIPE, SIG_IGN)");
        return 1;
    }

    install_signal_handlers();

    // хранилище выбирается ключом --storage global|sharded
    std::unique_ptr<IStorage> storage;
    if (cfg.storage == config::StorageKind::Sharded) {
        storage = std::make_unique<ShardedStorage>();
    } else {
        storage = std::make_unique<GlobalMutexStorage>();
    }

    ThreadPool pool(cfg.threads);
    net::HttpServer server(static_cast<std::uint16_t>(cfg.port), *storage, pool);

    std::cerr << "listening on port " << cfg.port << std::endl;
    if (!server.run(g_stop)) {
        std::perror("listen");
        return 1;
    }

    pool.shutdown();
    return 0;
}
