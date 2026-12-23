#include <zmq.h>

#include <csignal>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <sys/wait.h>

namespace {

constexpr int kBasePort = 40555;
constexpr int kPingTimeoutMs = 800;
constexpr int kExecTimeoutMs = 10000;

struct Node {
    int id;
    int port;
    pid_t pid;
    Node* left = nullptr;
    Node* right = nullptr;
};

Node* g_root = nullptr;
int g_next_port = kBasePort;

Node* find_node(int id) {
    Node* cur = g_root;
    while (cur != nullptr && cur->id != id) {
        cur = (id < cur->id) ? cur->left : cur->right;
    }
    return cur;
}

bool insert_node(int id, int port, pid_t pid) {
    Node** cur = &g_root;
    while (*cur != nullptr) {
        if (id == (*cur)->id) return false;
        cur = (id < (*cur)->id) ? &(*cur)->left : &(*cur)->right;
    }
    *cur = new Node{id, port, pid};
    return true;
}

Node* detach_min(Node*& root) {
    if (root->left == nullptr) {
        Node* m = root;
        root = root->right;
        return m;
    }
    return detach_min(root->left);
}

bool remove_node(int id, Node*& root, Node*& removed) {
    if (root == nullptr) return false;
    if (id < root->id) return remove_node(id, root->left, removed);
    if (id > root->id) return remove_node(id, root->right, removed);
    removed = root;
    if (root->left == nullptr) {
        root = root->right;
    } else if (root->right == nullptr) {
        root = root->left;
    } else {
        Node* m = detach_min(root->right);
        m->left = root->left;
        m->right = root->right;
        root = m;
    }
    return true;
}

template <typename F>
void in_order(Node* root, F&& fn) {
    if (root == nullptr) return;
    in_order(root->left, fn);
    fn(root);
    in_order(root->right, fn);
}

void free_tree(Node* root) {
    if (root == nullptr) return;
    free_tree(root->left);
    free_tree(root->right);
    delete root;
}

std::string self_dir() {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return ".";
    buf[n] = '\0';
    std::string path(buf);
    size_t pos = path.find_last_of('/');
    return pos == std::string::npos ? "." : path.substr(0, pos);
}

bool request(int port, const std::string& msg, int timeout_ms, std::string& reply) {
    void* ctx = zmq_ctx_new();
    void* sock = zmq_socket(ctx, ZMQ_REQ);
    int linger = 0;
    zmq_setsockopt(sock, ZMQ_LINGER, &linger, sizeof(linger));
    zmq_setsockopt(sock, ZMQ_SNDTIMEO, &timeout_ms, sizeof(timeout_ms));
    zmq_setsockopt(sock, ZMQ_RCVTIMEO, &timeout_ms, sizeof(timeout_ms));

    std::string endpoint = "tcp://127.0.0.1:" + std::to_string(port);
    bool ok = false;
    if (zmq_connect(sock, endpoint.c_str()) == 0 &&
        zmq_send(sock, msg.data(), msg.size(), 0) != -1) {
        char buf[1 << 20];
        int n = zmq_recv(sock, buf, sizeof(buf) - 1, 0);
        if (n != -1) {
            buf[n] = '\0';
            reply.assign(buf, n);
            ok = true;
        }
    }
    zmq_close(sock);
    zmq_ctx_term(ctx);
    return ok;
}

bool ping(int port) {
    std::string reply;
    return request(port, "ping", kPingTimeoutMs, reply) && reply == "pong";
}

pid_t spawn_compute(int id, int port) {
    pid_t pid = fork();
    if (pid == 0) {
        std::string exe = self_dir() + "/compute";
        std::string sid = std::to_string(id);
        std::string sport = std::to_string(port);
        execl(exe.c_str(), exe.c_str(), sid.c_str(), sport.c_str(), nullptr);
        _exit(1);
    }
    return pid;
}

void cmd_create(std::istringstream& args) {
    int id;
    if (!(args >> id)) {
        std::cout << "Error: Usage: create id [parent]\n";
        return;
    }

    if (find_node(id) != nullptr) {
        std::cout << "Error: Already exists\n";
        return;
    }
    int port = g_next_port++;
    pid_t pid = spawn_compute(id, port);
    if (pid < 0) {
        std::cout << "Error: Cannot fork process\n";
        return;
    }
    usleep(100000);  // give the child time to bind its socket
    if (!ping(port)) {
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        std::cout << "Error: Cannot start compute node\n";
        return;
    }
    insert_node(id, port, pid);
    std::cout << "Ok: " << pid << "\n";
}

void cmd_exec(std::istringstream& args, std::istream& in) {
    int id;
    if (!(args >> id)) {
        std::cout << "Error: Usage: exec id\n";
        return;
    }
    Node* node = find_node(id);
    if (node == nullptr) {
        std::cout << "Error:" << id << ": Not found\n";
        return;
    }
    std::string text, pattern;
    std::getline(in, text);
    std::getline(in, pattern);
    std::string reply;
    if (!request(node->port, "exec\n" + text + "\n" + pattern, kExecTimeoutMs, reply)) {
        std::cout << "Error:" << id << ": Node is unavailable\n";
        return;
    }
    if (reply == "-1") {
        std::cout << "Ok:" << id << ": -1\n";
    } else {
        std::cout << "Ok:" << id << ":" << reply << "\n";
    }
}

void cmd_pingall() {
    std::string dead;
    in_order(g_root, [&](Node* n) {
        if (!ping(n->port)) {
            if (!dead.empty()) dead += ";";
            dead += std::to_string(n->id);
        }
    });
    if (dead.empty()) {
        std::cout << "Ok: -1\n";
    } else {
        std::cout << "Ok: " << dead << "\n";
    }
}

void cmd_remove(std::istringstream& args) {
    int id;
    if (!(args >> id)) {
        std::cout << "Error: Usage: remove id\n";
        return;
    }
    Node* removed = nullptr;
    if (!remove_node(id, g_root, removed)) {
        std::cout << "Error:" << id << ": Not found\n";
        return;
    }
    std::string reply;
    request(removed->port, "exit", kPingTimeoutMs, reply);
    kill(removed->pid, SIGKILL);  // in case the node was already unreachable
    waitpid(removed->pid, nullptr, 0);
    delete removed;
    std::cout << "Ok\n";
}

void shutdown_children() {
    in_order(g_root, [](Node* n) {
        std::string reply;
        request(n->port, "exit", kPingTimeoutMs, reply);
        kill(n->pid, SIGKILL);
        waitpid(n->pid, nullptr, 0);
    });
    free_tree(g_root);
    g_root = nullptr;
}

}

int main() {
    std::cout << "Managing node started. Commands: create id [parent] | exec id | pingall | remove id | exit\n";
    std::string line;
    while (std::cout << "> " && std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;
        if (cmd == "create") {
            cmd_create(iss);
        } else if (cmd == "exec") {
            cmd_exec(iss, std::cin);
        } else if (cmd == "pingall") {
            cmd_pingall();
        } else if (cmd == "remove") {
            cmd_remove(iss);
        } else if (cmd == "exit") {
            break;
        } else {
            std::cout << "Error: Unknown command\n";
        }
    }
    shutdown_children();
    return 0;
}
