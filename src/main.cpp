#include <iostream>
#include <iomanip>
#include <string>
#include <vector>
#include <map>
#include <chrono>
#include <thread>
#include <fstream>
#include <sstream>
#include <unistd.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/statvfs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/route.h>
#include <ifaddrs.h>
#include <mach/mach.h>
#include <mach/vm_statistics.h>
#include <mach/mach_types.h>
#include <mach/message.h>
#include <mach/kern_return.h>
#include <mach/host_priv.h>
#include <mach/host_info.h>
#include <mach/vm_map.h>
#include <mach/processor_info.h>
#include <mach/processor.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>

struct CPUInfo {
    double usage_percent;
    int logical_cores;
    int physical_cores;
    double frequency_mhz;
};

struct MemoryInfo {
    double total_gb;
    double used_gb;
    double available_gb;
    double usage_percent;
    double cached_gb;
};

struct DiskInfo {
    double total_gb;
    double used_gb;
    double free_gb;
    double usage_percent;
    std::string filesystem;
};

struct NetworkInfo {
    uint64_t bytes_sent_total;
    uint64_t bytes_recv_total;
    uint64_t bytes_sent_per_sec;
    uint64_t bytes_recv_per_sec;
    uint64_t packets_sent;
    uint64_t packets_recv;
};

struct SystemInfo {
    time_t boot_time;
    double uptime_seconds;
    std::vector<double> load_average;
    int users_count;
};

class SystemMonitor {
private:
    NetworkInfo prev_net_stats;
    std::chrono::steady_clock::time_point last_net_update;

    std::string exec_command(const char* cmd) {
        std::array<char, 128> buffer;
        std::string result;
        std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(cmd, "r"), pclose);
        if (!pipe) {
            return "";
        }
        while (fgets(buffer.data(), buffer.size(), pipe.get()) != nullptr) {
            result += buffer.data();
        }
        return result;
    }

    uint64_t get_sysctl_uint64(const char* name) {
        uint64_t value = 0;
        size_t size = sizeof(value);
        sysctlbyname(name, &value, &size, NULL, 0);
        return value;
    }

    double get_sysctl_double(const char* name) {
        double value = 0.0;
        size_t size = sizeof(value);
        sysctlbyname(name, &value, &size, NULL, 0);
        return value;
    }

public:
    SystemMonitor() {
        prev_net_stats = {0, 0, 0, 0, 0, 0};
        last_net_update = std::chrono::steady_clock::now();
    }

    CPUInfo get_cpu_info() {
        CPUInfo info = {0.0, 0, 0, 0.0};

        // CPUコア数を取得
        info.logical_cores = get_sysctl_uint64("hw.logicalcpu");
        info.physical_cores = get_sysctl_uint64("hw.physicalcpu");

        // CPU使用率を取得 (簡易版)
        std::string top_output = exec_command("top -l 1 -n 0 | grep 'CPU usage'");
        if (!top_output.empty()) {
            size_t pos = top_output.find("CPU usage:");
            if (pos != std::string::npos) {
                std::string usage_str = top_output.substr(pos + 10);
                size_t percent_pos = usage_str.find("%");
                if (percent_pos != std::string::npos) {
                    try {
                        info.usage_percent = std::stod(usage_str.substr(0, percent_pos));
                    } catch (...) {
                        info.usage_percent = 0.0;
                    }
                }
            }
        }

        // CPU周波数を取得
        std::string freq_output = exec_command("sysctl -n hw.cpufrequency");
        if (!freq_output.empty()) {
            try {
                uint64_t freq_hz = std::stoull(freq_output);
                info.frequency_mhz = freq_hz / 1000000.0;
            } catch (...) {
                info.frequency_mhz = 0.0;
            }
        }

        return info;
    }

    MemoryInfo get_memory_info() {
        MemoryInfo info = {0.0, 0.0, 0.0, 0.0, 0.0};

        // 総メモリを取得
        uint64_t memsize = get_sysctl_uint64("hw.memsize");
        info.total_gb = memsize / (1024.0 * 1024.0 * 1024.0);

        // vm_statを使ってメモリ情報を取得
        vm_size_t page_size;
        mach_port_t mach_port = mach_host_self();
        vm_statistics64_data_t vm_stats;
        mach_msg_type_number_t count = sizeof(vm_stats) / sizeof(natural_t);

        if (host_page_size(mach_port, &page_size) == KERN_SUCCESS &&
            host_statistics64(mach_port, HOST_VM_INFO, (host_info64_t)&vm_stats, &count) == KERN_SUCCESS) {

            uint64_t total_pages = memsize / page_size;
            uint64_t free_pages = vm_stats.free_count;
            uint64_t active_pages = vm_stats.active_count;
            uint64_t inactive_pages = vm_stats.inactive_count;
            uint64_t wired_pages = vm_stats.wire_count;

            uint64_t used_pages = active_pages + wired_pages + inactive_pages;
            info.used_gb = (used_pages * page_size) / (1024.0 * 1024.0 * 1024.0);
            info.available_gb = (free_pages * page_size) / (1024.0 * 1024.0 * 1024.0);
            info.usage_percent = (info.used_gb / info.total_gb) * 100.0;
            info.cached_gb = (inactive_pages * page_size) / (1024.0 * 1024.0 * 1024.0);
        }

        return info;
    }

    std::map<std::string, DiskInfo> get_disk_info() {
        std::map<std::string, DiskInfo> disks;

        // df -k コマンドを使ってディスク情報を取得 (KB単位)
        std::string df_output = exec_command("df -k | tail -n +2");
        std::istringstream iss(df_output);
        std::string line;

        while (std::getline(iss, line)) {
            if (line.empty()) continue;

            std::istringstream line_iss(line);
            std::string filesystem, blocks_str, used_str, available_str, capacity_str;

            // マウントポイントを取得（最後のフィールド）
            std::vector<std::string> fields;
            std::string field;
            while (line_iss >> field) {
                fields.push_back(field);
            }

            if (fields.size() >= 6) {
                filesystem = fields[0];
                blocks_str = fields[1];
                used_str = fields[2];
                available_str = fields[3];
                capacity_str = fields[4];
                std::string mountpoint = fields.back();  // 最後のフィールドがマウントポイント

                try {
                    uint64_t blocks_kb = std::stoull(blocks_str);
                    uint64_t used_kb = std::stoull(used_str);
                    uint64_t available_kb = std::stoull(available_str);

                    // パーセントから数値に変換（"80%" -> 80.0）
                    double usage_percent = 0.0;
                    if (!capacity_str.empty() && capacity_str.back() == '%') {
                        std::string percent_str = capacity_str.substr(0, capacity_str.size() - 1);
                        usage_percent = std::stod(percent_str);
                    }

                    DiskInfo info;
                    info.total_gb = blocks_kb / (1024.0 * 1024.0);  // KB -> GB
                    info.used_gb = used_kb / (1024.0 * 1024.0);
                    info.free_gb = available_kb / (1024.0 * 1024.0);
                    info.usage_percent = usage_percent;
                    info.filesystem = filesystem;

                    disks[mountpoint] = info;
                } catch (const std::exception& e) {
                    // パースエラーを無視
                    continue;
                }
            }
        }

        return disks;
    }

    NetworkInfo get_network_info() {
        NetworkInfo info = {0, 0, 0, 0, 0, 0};

        // netstatコマンドを使ってネットワーク統計を取得
        std::string netstat_output = exec_command("netstat -ib | grep -E 'en[0-9]|eth[0-9]' | head -1");
        if (!netstat_output.empty()) {
            std::istringstream iss(netstat_output);
            std::string name, mtu, network, address, ipkts, ierrs, opkts, oerrs, coll, drop;

            if (iss >> name >> mtu >> network >> address >> ipkts >> ierrs >> opkts >> oerrs >> coll >> drop) {
                try {
                    info.packets_recv = std::stoull(ipkts);
                    info.packets_sent = std::stoull(opkts);
                } catch (...) {
                    info.packets_recv = 0;
                    info.packets_sent = 0;
                }
            }
        }

        // より詳細なネットワーク統計を取得
        std::string ifconfig_output = exec_command("ifconfig -v | grep -A 10 '^[a-zA-Z0-9]' | grep -E '(bytes|packets)' | head -4");
        std::istringstream ifconfig_iss(ifconfig_output);
        std::string ifconfig_line;

        while (std::getline(ifconfig_iss, ifconfig_line)) {
            if (ifconfig_line.find("RX bytes") != std::string::npos) {
                size_t pos = ifconfig_line.find("RX bytes:");
                if (pos != std::string::npos) {
                    std::string bytes_str = ifconfig_line.substr(pos + 9);
                    size_t space_pos = bytes_str.find(" ");
                    if (space_pos != std::string::npos) {
                        try {
                            info.bytes_recv_total = std::stoull(bytes_str.substr(0, space_pos));
                        } catch (...) {
                            info.bytes_recv_total = 0;
                        }
                    }
                }
            } else if (ifconfig_line.find("TX bytes") != std::string::npos) {
                size_t pos = ifconfig_line.find("TX bytes:");
                if (pos != std::string::npos) {
                    std::string bytes_str = ifconfig_line.substr(pos + 9);
                    size_t space_pos = bytes_str.find(" ");
                    if (space_pos != std::string::npos) {
                        try {
                            info.bytes_sent_total = std::stoull(bytes_str.substr(0, space_pos));
                        } catch (...) {
                            info.bytes_sent_total = 0;
                        }
                    }
                }
            }
        }

        // 速度計算
        auto now = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - last_net_update).count();

        if (duration > 0) {
            info.bytes_sent_per_sec = (info.bytes_sent_total - prev_net_stats.bytes_sent_total) / duration;
            info.bytes_recv_per_sec = (info.bytes_recv_total - prev_net_stats.bytes_recv_total) / duration;
        }

        prev_net_stats = info;
        last_net_update = now;

        return info;
    }

    SystemInfo get_system_info() {
        SystemInfo info = {0, 0.0, {0.0, 0.0, 0.0}, 0};

        // 起動時間を取得
        struct timeval boottime;
        size_t size = sizeof(boottime);
        if (sysctlbyname("kern.boottime", &boottime, &size, NULL, 0) == 0) {
            info.boot_time = boottime.tv_sec;
            info.uptime_seconds = time(NULL) - boottime.tv_sec;
        }

        // ロードアベレージを取得
        std::string uptime_output = exec_command("uptime");
        if (!uptime_output.empty()) {
            size_t load_pos = uptime_output.find("load averages:");
            if (load_pos != std::string::npos) {
                std::string load_str = uptime_output.substr(load_pos + 14);
                std::istringstream load_iss(load_str);
                std::string load1, load2, load3;
                if (load_iss >> load1 >> load2 >> load3) {
                    try {
                        info.load_average[0] = std::stod(load1);
                        info.load_average[1] = std::stod(load2);
                        info.load_average[2] = std::stod(load3);
                    } catch (...) {
                        info.load_average = {0.0, 0.0, 0.0};
                    }
                }
            }
        }

        // ユーザー数を取得
        std::string users_output = exec_command("who | wc -l");
        if (!users_output.empty()) {
            try {
                info.users_count = std::stoi(users_output);
            } catch (...) {
                info.users_count = 0;
            }
        }

        return info;
    }

    std::string format_text(const CPUInfo& cpu, const MemoryInfo& mem,
                           const std::map<std::string, DiskInfo>& disks,
                           const NetworkInfo& net, const SystemInfo& sys) {
        std::ostringstream oss;

        oss << "System Resource Monitor" << std::endl;
        oss << std::string(50, '=') << std::endl;

        // CPU情報
        oss << "CPU Information:" << std::endl;
        oss << "  Usage: " << std::fixed << std::setprecision(1) << cpu.usage_percent << "%" << std::endl;
        oss << "  Logical Cores: " << cpu.logical_cores << std::endl;
        oss << "  Physical Cores: " << cpu.physical_cores << std::endl;
        if (cpu.frequency_mhz > 0) {
            oss << "  Frequency: " << std::fixed << std::setprecision(0) << cpu.frequency_mhz << "MHz" << std::endl;
        }

        // メモリ情報
        oss << std::endl << "Memory Information:" << std::endl;
        oss << "  Total: " << std::fixed << std::setprecision(2) << mem.total_gb << " GB" << std::endl;
        oss << "  Used: " << std::fixed << std::setprecision(2) << mem.used_gb << " GB" << std::endl;
        oss << "  Available: " << std::fixed << std::setprecision(2) << mem.available_gb << " GB" << std::endl;
        oss << "  Usage: " << std::fixed << std::setprecision(1) << mem.usage_percent << "%" << std::endl;

        // ディスク情報
        oss << std::endl << "Disk Information:" << std::endl;
        for (const auto& [mount, info] : disks) {
            oss << "  " << mount << ":" << std::endl;
            oss << "    Total: " << std::fixed << std::setprecision(2) << info.total_gb << " GB" << std::endl;
            oss << "    Used: " << std::fixed << std::setprecision(2) << info.used_gb << " GB" << std::endl;
            oss << "    Free: " << std::fixed << std::setprecision(2) << info.free_gb << " GB" << std::endl;
            oss << "    Usage: " << std::fixed << std::setprecision(1) << info.usage_percent << "%" << std::endl;
        }

        // ネットワーク情報
        oss << std::endl << "Network Information:" << std::endl;
        oss << "  Bytes Sent: " << std::fixed << std::setprecision(2) << (net.bytes_sent_total / (1024.0 * 1024.0)) << " MB" << std::endl;
        oss << "  Bytes Received: " << std::fixed << std::setprecision(2) << (net.bytes_recv_total / (1024.0 * 1024.0)) << " MB" << std::endl;
        oss << "  Current Send Rate: " << (net.bytes_sent_per_sec / 1024) << " KB/s" << std::endl;
        oss << "  Current Receive Rate: " << (net.bytes_recv_per_sec / 1024) << " KB/s" << std::endl;

        return oss.str();
    }

    std::string format_compact(const CPUInfo& cpu, const MemoryInfo& mem,
                              const std::map<std::string, DiskInfo>& disks,
                              const NetworkInfo& net, const SystemInfo& sys) {
        std::ostringstream oss;

        oss << "System Resource Monitor" << std::endl;
        oss << std::string(50, '=') << std::endl;
        oss << "CPU: " << std::fixed << std::setprecision(1) << cpu.usage_percent << "% (" << cpu.logical_cores << " cores)" << std::endl;
        oss << "Memory: " << std::fixed << std::setprecision(1) << mem.used_gb << "GB/" << mem.total_gb << "GB (" << mem.usage_percent << "%)" << std::endl;

        // メインのディスク情報（/）
        if (!disks.empty()) {
            const auto& d = disks.begin()->second;  // 最初のディスクを使用
            oss << "Disk (/): " << std::fixed << std::setprecision(1) << d.used_gb << "GB/" << d.total_gb << "GB (" << d.usage_percent << "%)" << std::endl;
        }

        oss << "Network: ↓" << (net.bytes_recv_per_sec / 1024) << "KB/s ↑" << (net.bytes_sent_per_sec / 1024) << "KB/s" << std::endl;

        return oss.str();
    }

    std::string format_json(const CPUInfo& cpu, const MemoryInfo& mem,
                           const std::map<std::string, DiskInfo>& disks,
                           const NetworkInfo& net, const SystemInfo& sys) {
        std::ostringstream oss;

        oss << "{" << std::endl;
        oss << "  \"timestamp\": " << time(NULL) << "," << std::endl;
        oss << "  \"cpu\": {" << std::endl;
        oss << "    \"usage_percent\": " << cpu.usage_percent << "," << std::endl;
        oss << "    \"count_logical\": " << cpu.logical_cores << "," << std::endl;
        oss << "    \"count_physical\": " << cpu.physical_cores << "," << std::endl;
        oss << "    \"frequency_mhz\": " << cpu.frequency_mhz << std::endl;
        oss << "  }," << std::endl;
        oss << "  \"memory\": {" << std::endl;
        oss << "    \"total_gb\": " << mem.total_gb << "," << std::endl;
        oss << "    \"used_gb\": " << mem.used_gb << "," << std::endl;
        oss << "    \"available_gb\": " << mem.available_gb << "," << std::endl;
        oss << "    \"usage_percent\": " << mem.usage_percent << "," << std::endl;
        oss << "    \"cached_gb\": " << mem.cached_gb << std::endl;
        oss << "  }," << std::endl;
        oss << "  \"disk\": {" << std::endl;

        bool first = true;
        for (const auto& [mount, info] : disks) {
            if (!first) oss << "," << std::endl;
            oss << "    \"" << mount << "\": {" << std::endl;
            oss << "      \"total_gb\": " << info.total_gb << "," << std::endl;
            oss << "      \"used_gb\": " << info.used_gb << "," << std::endl;
            oss << "      \"free_gb\": " << info.free_gb << "," << std::endl;
            oss << "      \"usage_percent\": " << info.usage_percent << "," << std::endl;
            oss << "      \"filesystem\": \"" << info.filesystem << "\"" << std::endl;
            oss << "    }";
            first = false;
        }
        oss << std::endl << "  }," << std::endl;
        oss << "  \"network\": {" << std::endl;
        oss << "    \"bytes_sent_total\": " << net.bytes_sent_total << "," << std::endl;
        oss << "    \"bytes_recv_total\": " << net.bytes_recv_total << "," << std::endl;
        oss << "    \"bytes_sent_per_sec\": " << net.bytes_sent_per_sec << "," << std::endl;
        oss << "    \"bytes_recv_per_sec\": " << net.bytes_recv_per_sec << "," << std::endl;
        oss << "    \"packets_sent\": " << net.packets_sent << "," << std::endl;
        oss << "    \"packets_recv\": " << net.packets_recv << std::endl;
        oss << "  }" << std::endl;
        oss << "}" << std::endl;

        return oss.str();
    }
};

void print_usage(const char* program_name) {
    std::cout << "System Resource Monitor (C++版)" << std::endl;
    std::cout << "Usage: " << program_name << " [options]" << std::endl;
    std::cout << std::endl;
    std::cout << "Options:" << std::endl;
    std::cout << "  -f, --format FORMAT    Output format: text, compact, json (default: text)" << std::endl;
    std::cout << "  -m, --monitor          Continuous monitoring mode" << std::endl;
    std::cout << "  -i, --interval SEC     Monitoring interval in seconds (default: 2.0)" << std::endl;
    std::cout << "  -o, --output FILE      Output to file instead of stdout" << std::endl;
    std::cout << "  -h, --help             Show this help message" << std::endl;
    std::cout << std::endl;
    std::cout << "Examples:" << std::endl;
    std::cout << "  " << program_name << "                    # Show current resources" << std::endl;
    std::cout << "  " << program_name << " --format compact    # Compact output" << std::endl;
    std::cout << "  " << program_name << " --monitor           # Continuous monitoring" << std::endl;
    std::cout << "  " << program_name << " --monitor --interval 1  # Monitor every 1 second" << std::endl;
}

int main(int argc, char* argv[]) {
    std::string format = "text";
    bool monitor = false;
    double interval = 2.0;
    std::string output_file;

    // 引数解析
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "-f" || arg == "--format") {
            if (i + 1 < argc) {
                format = argv[++i];
            }
        } else if (arg == "-m" || arg == "--monitor") {
            monitor = true;
        } else if (arg == "-i" || arg == "--interval") {
            if (i + 1 < argc) {
                interval = std::atof(argv[++i]);
            }
        } else if (arg == "-o" || arg == "--output") {
            if (i + 1 < argc) {
                output_file = argv[++i];
            }
        } else if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        }
    }

    SystemMonitor monitor_obj;

    auto print_info = [&]() {
        auto cpu = monitor_obj.get_cpu_info();
        auto mem = monitor_obj.get_memory_info();
        auto disks = monitor_obj.get_disk_info();
        auto net = monitor_obj.get_network_info();
        auto sys = monitor_obj.get_system_info();

        std::string output;
        if (format == "compact") {
            output = monitor_obj.format_compact(cpu, mem, disks, net, sys);
        } else if (format == "json") {
            output = monitor_obj.format_json(cpu, mem, disks, net, sys);
        } else {
            output = monitor_obj.format_text(cpu, mem, disks, net, sys);
        }

        if (!output_file.empty()) {
            std::ofstream ofs(output_file);
            if (ofs) {
                ofs << output;
                std::cout << "Report saved to: " << output_file << std::endl;
            } else {
                std::cerr << "Error: Cannot write to file " << output_file << std::endl;
            }
        } else {
            std::cout << output;
        }
    };

    if (monitor) {
        std::cout << "System Resource Monitor (Press Ctrl+C to stop)" << std::endl;
        std::cout << std::string(50, '=') << std::endl;

        while (true) {
            // 画面クリア
            std::cout << "\033[2J\033[H";
            print_info();
            std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(interval * 1000)));
        }
    } else {
        print_info();
    }

    return 0;
}