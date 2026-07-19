#include "mail_service.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <random>
#include <sstream>

namespace {

namespace fs = std::filesystem;

fs::path mail_root() { return fs::path("mail"); }
fs::path inbox_dir() { return mail_root() / "inbox"; }
fs::path outbox_dir() { return mail_root() / "outbox"; }
fs::path relay_dir() { return mail_root() / "relay"; }
fs::path sent_dir() { return mail_root() / "sent"; }
fs::path receipts_dir() { return mail_root() / "receipts"; }
fs::path attachments_dir() { return mail_root() / "attachments"; }

fs::path folder_dir(const std::string& folder) {
    if (folder == "inbox") return inbox_dir();
    if (folder == "outbox") return outbox_dir();
    if (folder == "relay") return relay_dir();
    if (folder == "sent") return sent_dir();
    if (folder == "receipts") return receipts_dir();

    return {};
}

uint64_t now_seconds() {
    using clock = std::chrono::system_clock;
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            clock::now().time_since_epoch())
            .count());
}

void ensure_mail_tree() {
    fs::create_directories(inbox_dir());
    fs::create_directories(outbox_dir());
    fs::create_directories(relay_dir());
    fs::create_directories(sent_dir());
    fs::create_directories(receipts_dir());
    fs::create_directories(attachments_dir());
}

std::string sanitize_filename(std::string value) {
    for (char& c : value) {
        const bool ok =
            (c >= 'a' && c <= 'z') ||
            (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') ||
            c == '-' ||
            c == '_';

        if (!ok) {
            c = '_';
        }
    }

    if (value.empty()) {
        return "mail";
    }

    return value;
}

std::string make_id(const std::string& from, const std::string& to) {
    static std::mt19937_64 rng(std::random_device{}());

    std::stringstream ss;
    ss << "mail_"
       << now_seconds()
       << "_"
       << std::hex
       << std::setw(16)
       << std::setfill('0')
       << rng()
       << "_"
       << sanitize_filename(from)
       << "_"
       << sanitize_filename(to);

    return ss.str();
}

std::string escape_json(const std::string& value) {
    std::stringstream out;

    for (unsigned char c : value) {
        switch (c) {
        case '\\':
            out << "\\\\";
            break;
        case '"':
            out << "\\\"";
            break;
        case '\b':
            out << "\\b";
            break;
        case '\f':
            out << "\\f";
            break;
        case '\n':
            out << "\\n";
            break;
        case '\r':
            out << "\\r";
            break;
        case '\t':
            out << "\\t";
            break;
        default:
            if (c < 0x20) {
                out << "\\u"
                    << std::hex
                    << std::setw(4)
                    << std::setfill('0')
                    << static_cast<int>(c);
            }
            else {
                out << static_cast<char>(c);
            }
            break;
        }
    }

    return out.str();
}

int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool parse_hex4(const std::string& value, size_t pos, uint32_t& codepoint) {
    if (pos + 4 > value.size()) {
        return false;
    }

    uint32_t parsed = 0;
    for (size_t i = 0; i < 4; ++i) {
        int digit = hex_value(value[pos + i]);
        if (digit < 0) {
            return false;
        }
        parsed = (parsed << 4) | static_cast<uint32_t>(digit);
    }

    codepoint = parsed;
    return true;
}

void append_utf8(std::string& out, uint32_t codepoint) {
    if (codepoint <= 0x7f) {
        out.push_back(static_cast<char>(codepoint));
        return;
    }

    if (codepoint <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        return;
    }

    if (codepoint <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
        return;
    }

    if (codepoint <= 0x10ffff) {
        out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}

std::string unescape_json(const std::string& value) {
    std::string out;
    out.reserve(value.size());

    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] != '\\' || i + 1 >= value.size()) {
            out.push_back(value[i]);
            continue;
        }

        const char c = value[++i];

        switch (c) {
        case '\\':
            out.push_back('\\');
            break;
        case '"':
            out.push_back('"');
            break;
        case 'b':
            out.push_back('\b');
            break;
        case 'f':
            out.push_back('\f');
            break;
        case 'n':
            out.push_back('\n');
            break;
        case 'r':
            out.push_back('\r');
            break;
        case 't':
            out.push_back('\t');
            break;
        case '/':
            out.push_back('/');
            break;
        case 'u': {
            uint32_t codepoint = 0;
            if (!parse_hex4(value, i + 1, codepoint)) {
                out.push_back('u');
                break;
            }

            i += 4;
            if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
                uint32_t low = 0;
                if (i + 6 < value.size() &&
                    value[i + 1] == '\\' &&
                    value[i + 2] == 'u' &&
                    parse_hex4(value, i + 3, low) &&
                    low >= 0xdc00 &&
                    low <= 0xdfff) {
                    codepoint = 0x10000 +
                        ((codepoint - 0xd800) << 10) +
                        (low - 0xdc00);
                    i += 6;
                }
                else {
                    codepoint = 0xfffd;
                }
            }
            else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
                codepoint = 0xfffd;
            }

            append_utf8(out, codepoint);
            break;
        }
        default:
            out.push_back(c);
            break;
        }
    }

    return out;
}

std::string serialize_mail(const MailMessage& mail) {
    std::stringstream out;

    out << "{\n";
    out << "  \"type\": \"" << escape_json(mail.type) << "\",\n";
    out << "  \"id\": \"" << escape_json(mail.id) << "\",\n";
    out << "  \"from\": \"" << escape_json(mail.from) << "\",\n";
    out << "  \"to\": \"" << escape_json(mail.to) << "\",\n";
    out << "  \"created\": " << mail.created << ",\n";
    out << "  \"ttl\": " << mail.ttl << ",\n";
    out << "  \"attempts\": " << mail.attempts << ",\n";
    out << "  \"last_attempt\": " << mail.last_attempt << ",\n";
    out << "  \"subject\": \"" << escape_json(mail.subject) << "\",\n";
    out << "  \"body\": \"" << escape_json(mail.body) << "\",\n";
    out << "  \"attachments\": [\n";

    for (size_t i = 0; i < mail.attachments.size(); ++i) {
        const MailObject& item = mail.attachments[i];

        out << "    {\n";
        out << "      \"kind\": \"" << escape_json(item.kind) << "\",\n";
        out << "      \"name\": \"" << escape_json(item.name) << "\",\n";
        out << "      \"hash\": \"" << escape_json(item.hash) << "\",\n";
        out << "      \"size\": " << item.size << ",\n";
        out << "      \"encoding\": \"" << escape_json(item.encoding) << "\",\n";
        out << "      \"value\": \"" << escape_json(item.value) << "\"\n";
        out << "    }";

        if (i + 1 < mail.attachments.size()) {
            out << ",";
        }

        out << "\n";
    }

    out << "  ]\n";
    out << "}\n";

    return out.str();
}

std::string serialize_receipt(const MailReceipt& receipt) {
    std::stringstream out;

    out << "{\n";
    out << "  \"type\": \"" << escape_json(receipt.type) << "\",\n";
    out << "  \"id\": \"" << escape_json(receipt.id) << "\",\n";
    out << "  \"mail_id\": \"" << escape_json(receipt.mail_id) << "\",\n";
    out << "  \"from\": \"" << escape_json(receipt.from) << "\",\n";
    out << "  \"to\": \"" << escape_json(receipt.to) << "\",\n";
    out << "  \"created\": " << receipt.created << ",\n";
    out << "  \"status\": \"" << escape_json(receipt.status) << "\"\n";
    out << "}\n";

    return out.str();
}

bool write_text_file(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);

    if (!out.good()) {
        return false;
    }

    out << data;
    return out.good();
}

std::string read_text_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);

    if (!in.good()) {
        return {};
    }

    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

size_t skip_ws(const std::string& text, size_t pos) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) {
        ++pos;
    }

    return pos;
}

std::string find_json_string(const std::string& text, const std::string& key) {
    const std::string marker = "\"" + key + "\"";
    size_t pos = text.find(marker);

    if (pos == std::string::npos) {
        return {};
    }

    pos = text.find(':', pos + marker.size());

    if (pos == std::string::npos) {
        return {};
    }

    pos = skip_ws(text, pos + 1);

    if (pos >= text.size() || text[pos] != '"') {
        return {};
    }

    ++pos;
    std::string value;
    bool escaped = false;

    for (; pos < text.size(); ++pos) {
        const char c = text[pos];

        if (escaped) {
            value.push_back('\\');
            value.push_back(c);
            escaped = false;
            continue;
        }

        if (c == '\\') {
            escaped = true;
            continue;
        }

        if (c == '"') {
            break;
        }

        value.push_back(c);
    }

    return unescape_json(value);
}

uint64_t find_json_uint64(const std::string& text, const std::string& key) {
    const std::string marker = "\"" + key + "\"";
    size_t pos = text.find(marker);

    if (pos == std::string::npos) {
        return 0;
    }

    pos = text.find(':', pos + marker.size());

    if (pos == std::string::npos) {
        return 0;
    }

    pos = skip_ws(text, pos + 1);

    uint64_t value = 0;

    while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]))) {
        value = value * 10 + static_cast<uint64_t>(text[pos] - '0');
        ++pos;
    }

    return value;
}

int find_json_int(const std::string& text, const std::string& key) {
    return static_cast<int>(find_json_uint64(text, key));
}

std::vector<std::string> split_json_objects(const std::string& text) {
    std::vector<std::string> objects;
    int depth = 0;
    bool in_string = false;
    bool escaped = false;
    size_t start = std::string::npos;

    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];

        if (in_string) {
            if (escaped) {
                escaped = false;
            }
            else if (c == '\\') {
                escaped = true;
            }
            else if (c == '"') {
                in_string = false;
            }
            continue;
        }

        if (c == '"') {
            in_string = true;
            continue;
        }

        if (c == '{') {
            if (depth == 0) {
                start = i;
            }

            ++depth;
        }
        else if (c == '}') {
            --depth;

            if (depth == 0 && start != std::string::npos) {
                objects.push_back(text.substr(start, i - start + 1));
                start = std::string::npos;
            }
        }
    }

    return objects;
}

std::vector<MailObject> parse_attachments(const std::string& text) {
    std::vector<MailObject> attachments;
    const std::string marker = "\"attachments\"";
    size_t pos = text.find(marker);

    if (pos == std::string::npos) {
        return attachments;
    }

    pos = text.find('[', pos + marker.size());

    if (pos == std::string::npos) {
        return attachments;
    }

    int depth = 1;
    bool in_string = false;
    bool escaped = false;
    const size_t start = pos + 1;
    size_t end = start;

    for (++pos; pos < text.size(); ++pos) {
        const char c = text[pos];

        if (in_string) {
            if (escaped) {
                escaped = false;
            }
            else if (c == '\\') {
                escaped = true;
            }
            else if (c == '"') {
                in_string = false;
            }
            continue;
        }

        if (c == '"') {
            in_string = true;
        }
        else if (c == '[') {
            ++depth;
        }
        else if (c == ']') {
            --depth;

            if (depth == 0) {
                end = pos;
                break;
            }
        }
    }

    for (const std::string& object_text : split_json_objects(text.substr(start, end - start))) {
        MailObject item;
        item.kind = find_json_string(object_text, "kind");
        item.name = find_json_string(object_text, "name");
        item.hash = find_json_string(object_text, "hash");
        item.size = find_json_uint64(object_text, "size");
        item.encoding = find_json_string(object_text, "encoding");
        item.value = find_json_string(object_text, "value");

        attachments.push_back(item);
    }

    return attachments;
}

MailMessage parse_mail(const std::string& text) {
    MailMessage mail;

    mail.type = find_json_string(text, "type");
    mail.id = find_json_string(text, "id");
    mail.from = find_json_string(text, "from");
    mail.to = find_json_string(text, "to");
    mail.created = find_json_uint64(text, "created");
    mail.ttl = find_json_int(text, "ttl");
    mail.attempts = find_json_int(text, "attempts");
    mail.last_attempt = find_json_uint64(text, "last_attempt");
    mail.subject = find_json_string(text, "subject");
    mail.body = find_json_string(text, "body");
    mail.attachments = parse_attachments(text);

    if (mail.type.empty()) {
        mail.type = "MAIL";
    }

    return mail;
}

MailReceipt parse_receipt(const std::string& text) {
    MailReceipt receipt;

    receipt.type = find_json_string(text, "type");
    receipt.id = find_json_string(text, "id");
    receipt.mail_id = find_json_string(text, "mail_id");
    receipt.from = find_json_string(text, "from");
    receipt.to = find_json_string(text, "to");
    receipt.created = find_json_uint64(text, "created");
    receipt.status = find_json_string(text, "status");

    if (receipt.type.empty()) {
        receipt.type = "MAIL_RECEIPT";
    }

    return receipt;
}

fs::path mail_file_path(const fs::path& dir, const std::string& id) {
    return dir / (sanitize_filename(id) + ".json");
}

} // namespace

MailMessage create_mail(
    const std::string& from,
    const std::string& to,
    const std::string& subject,
    const std::string& body,
    const std::vector<MailObject>& attachments,
    int ttl) {

    MailMessage mail;

    mail.id = make_id(from, to);
    mail.from = from;
    mail.to = to;
    mail.created = now_seconds();
    mail.ttl = ttl;
    mail.subject = subject;
    mail.body = body;
    mail.attachments = attachments;

    return mail;
}

bool save_to_outbox(const MailMessage& mail) {
    ensure_mail_tree();
    return write_text_file(mail_file_path(outbox_dir(), mail.id), serialize_mail(mail));
}

std::vector<MailMessage> load_outbox() {
    ensure_mail_tree();

    std::vector<MailMessage> list;

    for (const fs::directory_entry& entry : fs::directory_iterator(outbox_dir())) {
        if (!entry.is_regular_file()) {
            continue;
        }

        MailMessage mail = parse_mail(read_text_file(entry.path()));

        if (!mail.id.empty()) {
            list.push_back(mail);
        }
    }

    std::sort(
        list.begin(),
        list.end(),
        [](const MailMessage& left, const MailMessage& right) {
            return left.created < right.created;
        });

    return list;
}

bool move_to_sent(const std::string& mail_id) {
    ensure_mail_tree();

    const fs::path source = mail_file_path(outbox_dir(), mail_id);
    const fs::path target = mail_file_path(sent_dir(), mail_id);

    if (!fs::exists(source)) {
        return false;
    }

    std::error_code ec;
    fs::rename(source, target, ec);

    if (!ec) {
        return true;
    }

    fs::copy_file(source, target, fs::copy_options::overwrite_existing, ec);

    if (ec) {
        return false;
    }

    fs::remove(source, ec);
    return !ec;
}

bool save_to_inbox(const MailMessage& mail) {
    ensure_mail_tree();
    return write_text_file(mail_file_path(inbox_dir(), mail.id), serialize_mail(mail));
}

bool save_to_relay(const MailMessage& mail) {
    ensure_mail_tree();
    return write_text_file(mail_file_path(relay_dir(), mail.id), serialize_mail(mail));
}

MailReceipt generate_receipt(
    const MailMessage& mail,
    const std::string& receiver_node_id,
    const std::string& status) {

    ensure_mail_tree();

    MailReceipt receipt;
    receipt.id = "receipt_" + mail.id;
    receipt.mail_id = mail.id;
    receipt.from = receiver_node_id;
    receipt.to = mail.from;
    receipt.created = now_seconds();
    receipt.status = status;

    write_text_file(mail_file_path(receipts_dir(), receipt.id), serialize_receipt(receipt));

    return receipt;
}

bool save_receipt(const MailReceipt& receipt) {
    ensure_mail_tree();
    return write_text_file(mail_file_path(receipts_dir(), receipt.id), serialize_receipt(receipt));
}

std::string mail_to_json(const MailMessage& mail) {
    return serialize_mail(mail);
}

MailMessage mail_from_json(const std::string& json) {
    return parse_mail(json);
}

std::string receipt_to_json(const MailReceipt& receipt) {
    return serialize_receipt(receipt);
}

MailReceipt receipt_from_json(const std::string& json) {
    return parse_receipt(json);
}

std::vector<MailMessage> load_mail_folder(const std::string& folder) {
    ensure_mail_tree();

    std::vector<MailMessage> list;
    const fs::path dir = folder_dir(folder);

    if (dir.empty() || !fs::exists(dir) || folder == "receipts") {
        return list;
    }

    for (const fs::directory_entry& entry : fs::directory_iterator(dir)) {
        if (!entry.is_regular_file()) {
            continue;
        }

        MailMessage mail = parse_mail(read_text_file(entry.path()));

        if (!mail.id.empty()) {
            list.push_back(mail);
        }
    }

    std::sort(
        list.begin(),
        list.end(),
        [](const MailMessage& left, const MailMessage& right) {
            return left.created > right.created;
        });

    return list;
}

std::vector<MailReceipt> load_receipts() {
    ensure_mail_tree();

    std::vector<MailReceipt> list;

    for (const fs::directory_entry& entry : fs::directory_iterator(receipts_dir())) {
        if (!entry.is_regular_file()) {
            continue;
        }

        MailReceipt receipt = parse_receipt(read_text_file(entry.path()));

        if (!receipt.id.empty()) {
            list.push_back(receipt);
        }
    }

    std::sort(
        list.begin(),
        list.end(),
        [](const MailReceipt& left, const MailReceipt& right) {
            return left.created > right.created;
        });

    return list;
}

std::optional<MailMessage> read_mail(const std::string& id) {
    ensure_mail_tree();

    const std::vector<std::string> folders = {
        "inbox",
        "outbox",
        "sent",
        "relay"
    };

    for (const std::string& folder : folders) {
        const fs::path path = mail_file_path(folder_dir(folder), id);

        if (!fs::exists(path)) {
            continue;
        }

        MailMessage mail = parse_mail(read_text_file(path));

        if (!mail.id.empty()) {
            return mail;
        }
    }

    return std::nullopt;
}

std::optional<MailReceipt> read_receipt(const std::string& id) {
    ensure_mail_tree();

    const fs::path path = mail_file_path(receipts_dir(), id);

    if (!fs::exists(path)) {
        return std::nullopt;
    }

    MailReceipt receipt = parse_receipt(read_text_file(path));

    if (receipt.id.empty()) {
        return std::nullopt;
    }

    return receipt;
}

bool delete_mail_object(const std::string& id) {
    ensure_mail_tree();

    const std::vector<fs::path> folders = {
        inbox_dir(),
        outbox_dir(),
        sent_dir(),
        receipts_dir(),
        relay_dir()
    };

    bool removed = false;

    for (const fs::path& dir : folders) {
        const fs::path path = mail_file_path(dir, id);

        if (!fs::exists(path)) {
            continue;
        }

        std::error_code ec;
        fs::remove(path, ec);
        removed = removed || !ec;
    }

    return removed;
}
