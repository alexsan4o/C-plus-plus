//
// mdbBroot — восстановление пароля базы Microsoft Access (.mdb, Jet 3 / Jet 4).
//
// Пароль в Jet-базах не хешируется: он хранится в page 0 файла и лишь замаскирован XOR,
// поэтому восстанавливается мгновенно, без перебора. Здесь реализован разбор заголовка
// (см. brootMDBFile.cpp и docs/README.md).
//
// Учебное задание по курсу «Защита программ и данных».
//

#include <iostream>
#include <string>

#include "brootMDBFile.h"
#include "console.h"

namespace {

const char *versionName(bf::jet::Version version) {
    return version == bf::jet::Version::Jet3
               ? "Jet 3 (Microsoft Access 97)"
               : "Jet 4 (Microsoft Access 2000-2003)";
}

void printInfo(const bf::jet::DatabaseInfo &info) {
    bf::printlnUtf8("");
    bf::printlnUtf8("Версия формата   : " + std::string(versionName(info.version)));
    bf::printlnUtf8("Размер страницы  : " + std::to_string(info.pageSize) + " байт");
    bf::printlnUtf8("Кодовая страница : " + std::to_string(info.codePage));
    bf::printlnUtf8("Порядок сортировки (LCID): " + std::to_string(info.sortOrder));

    if (info.version == bf::jet::Version::Jet4) {
        bf::printlnUtf8("Дата создания    : " + std::to_string(info.creationDate) +
                        " дней от 30.12.1899 (из неё строится маска пароля)");
    }
}

int processFile(const std::string &path) {
    bf::jet::DatabaseInfo info;
    std::string error;

    bf::printlnUtf8("Файл: " + path);

    if (!bf::jet::GetJetDatabasePassword(path, info, error)) {
        bf::printlnUtf8("Ошибка: " + error);
        return 2;
    }

    printInfo(info);

    if (!info.hasPassword) {
        bf::printlnUtf8("");
        bf::printlnUtf8("Пароль на базу не установлен — подбирать нечего.");
        return 0;
    }

    bf::printlnUtf8("");
    bf::printlnUtf8("Пароль базы: " + info.password);
    bf::printlnUtf8("");
    bf::printlnUtf8("Проверка: откройте файл в Access и введите этот пароль.");

    return 0;
}

void printHelp() {
    bf::printlnUtf8("Использование:");
    bf::printlnUtf8("  mdbBroot <файл.mdb>   — показать пароль базы");
    bf::printlnUtf8("  mdbBroot             — спросить путь к файлу");
    bf::printlnUtf8("  mdbBroot --selftest  — самопроверка декодера без файла");
    bf::printlnUtf8("  mdbBroot --help      — эта справка");
    bf::printlnUtf8("");
    bf::printlnUtf8("Поддерживаются Jet 3 (Access 97) и Jet 4 (Access 2000-2003).");
    bf::printlnUtf8("Файлы .accdb (ACE) используют AES/RC4 и здесь не поддерживаются.");
}

} // namespace

int main(int argc, char **argv) {
    bf::initConsole();

    bf::printlnUtf8("mdbBroot — восстановление пароля базы Microsoft Access (.mdb)");
    bf::printlnUtf8("сборка: " + bf::buildStamp());
    bf::printlnUtf8("Учебное задание, курс «Защита программ и данных».");
    bf::printlnUtf8("");

    // Аргументы берутся в UTF-8 (bf::commandLineArgs): argv приходит в ANSI-кодировке,
    // в которой кириллический путь к базе не читается.
    const std::vector<std::string> args = bf::commandLineArgs(argc, argv);
    const std::string firstArg = args.size() > 1 ? args[1] : "";

    if (firstArg == "--help" || firstArg == "-h" || firstArg == "/?") {
        printHelp();
        bf::pauseBeforeExit();
        return 0;
    }

    if (firstArg == "--selftest") {
        const bool ok = bf::jet::runSelfTest(bf::consoleStream());
        bf::pauseBeforeExit();
        return ok ? 0 : 1;
    }

    if (!firstArg.empty()) {
        const int result = processFile(firstArg);
        bf::pauseBeforeExit();
        return result;
    }

    bf::printUtf8("Путь к MDB-файлу: ");
    // Ввод — через ReadConsoleW (bf::readLineUtf8): тогда кириллица, набранная
    // в консоли, приходит как Unicode, а не как байты cp866.
    std::string path = bf::readLineUtf8();

    // Убираем кавычки и пробелы, которые появляются при перетаскивании файла в консоль.
    while (!path.empty() && (path.front() == '"' || path.front() == ' ')) {
        path.erase(path.begin());
    }
    while (!path.empty() && (path.back() == '"' || path.back() == ' ')) {
        path.pop_back();
    }

    if (path.empty()) {
        bf::printlnUtf8("Путь не указан.");
        bf::pauseBeforeExit();
        return 1;
    }

    const int result = processFile(path);
    bf::pauseBeforeExit();
    return result;
}
