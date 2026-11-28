#include "brootWithBase.h"
#include "brootWithRandPass.h"
#include "brootForceWithMask.h"
#include "brootMDBFile.h"

int main() {
    //std::vector <std::string> basePass;

    int8_t thisIsWord = 0;

    std::fstream file("basic_weak_passwords.txt");

    if (!file.is_open()) {
        std::cerr << "Unable to open file." << std::endl;
        return 0;
    }

    std::wcout << L"Try brootforce with basic week passwords..." << std::endl;

    std::string pass;

    while (getline(file, pass)) {
        std::sort(pass.begin(), pass.end());
        do {
            switch (tryBrootWithBase(pass)) {
                case 0: {
                    std::wcout << L"BrootForce completed successfully." << std::endl;
                    file.close();
                    return 0;
                    break;
                }
                case 1: {
                    std::wcout << L"Windows does not found" << std::endl;
                    thisIsWord+=1;
                    break;
                }
                case -1: {
                    std::wcout << L"Time out." << std::endl;
                    thisIsWord+=1;
                    break;
                }
                default: {
                    thisIsWord+=1;
                    break;
                }
            }
        } while (std::next_permutation(pass.begin(), pass.end()));
    }

    std::vector alphabet = {
        'a', 'b', 'c', 'd', 'e', 'f', 'g',
        'h', 'i', 'j', 'k', 'l', 'm', 'n',
        'o', 'p', 'q', 'r', 's', 't', 'u',
        'v', 'w', 'x', 'y', 'z',
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
         'A', 'B', 'C', 'D', 'E', 'F', 'G',
        'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
        'Q', 'R', 'S', 'T', 'U', 'W', 'X', 'Y', 'Z',
        '{', '}', '[', ']', '/', '!', '@', '#', '$', '%', '&',
        '*', '-', '_', '+', '=', ';', ':', '|', '<', '>', '?'
    };

    std::wcout << L"Try brootforce with random passwords..." << std::endl;

    switch (brootWithUniqPswd(alphabet)) {
        case 0: {
            std::wcout << L"BrootForce completed successfully." << std::endl;
            file.close();
            return 0;
            break;
        }
        case 1: {
            std::wcout << L"Windows does not found" << std::endl;
            thisIsWord+=1;
            break;
        }
        case -1: {
            std::wcout << L"Attempts exhausted." << std::endl;
            thisIsWord+=1;
            break;
        }
        default: {
            thisIsWord+=1;
            break;
        }
    }

    std::wcout << L"Try broot force with masked passwords..." << std::endl;

    std::vector <std::string> surNames = {"Tugovikov", "Svetov"};

    for (const auto& surName : surNames) {
        switch (generateMaskedPassword(surName)) {
            case 0: {
                std::wcout << L"BrootForce completed successfully." << std::endl;
                file.close();
                return 0;
                break;
            }
            case -1: {
                std::wcout << L"Invalid surname length." << std::endl;
                thisIsWord+=1;
                break;
            }
            case 1: {
                std::wcout << L"Windows does not found" << std::endl;
                thisIsWord+=1;
                break;
            }
            case 2: {
                std::wcout << L"Attempts exhausted." << std::endl;
                thisIsWord+=1;
                break;
            }
            default: {
                thisIsWord+=1;
                break;
            }
        }
    }

    if (thisIsWord != 0) {
        std::wcout << L"Opened window is not a word" << std::endl;
        std::wcout << L"Try brootforce MDB-type file..." << std::endl;

        std::string path;
        std::wstring mdbPassword;

        std::wcout << L"Input path to your MDB file: ";
        std::getline(std::cin, path);

        if (std::string error; GetJet4DatabasePassword(path, mdbPassword, error)) {
            if (mdbPassword.empty()) {
                std::wcout << L"Cannot find the password for mdb." << std::endl;
            } else {
                std::wcout << L"Your password for MDB: " << mdbPassword << std::endl;
                file.close();
                return 0;
            }

        } else {
            std::cout << "Something went wrong.\n" << error << std::endl;
        }
    }

    file.close();
    std::wcout << L"I can`t broot your file..." << std::endl;
    return 10;
}