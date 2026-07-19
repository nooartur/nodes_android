#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct MailObject {
    std::string kind;
    std::string name;
    std::string hash;
    std::string value;
    std::string encoding;
    uint64_t size = 0;
};

struct MailMessage {
    std::string type = "MAIL";
    std::string id;
    std::string from;
    std::string to;
    uint64_t created = 0;
    int ttl = 20;
    int attempts = 0;
    uint64_t last_attempt = 0;
    std::string subject;
    std::string body;
    std::vector<MailObject> attachments;
};

struct MailReceipt {
    std::string type = "MAIL_RECEIPT";
    std::string id;
    std::string mail_id;
    std::string from;
    std::string to;
    uint64_t created = 0;
    std::string status = "received";
};

MailMessage create_mail(
    const std::string& from,
    const std::string& to,
    const std::string& subject,
    const std::string& body,
    const std::vector<MailObject>& attachments = {},
    int ttl = 20);

bool save_to_outbox(const MailMessage& mail);

std::vector<MailMessage> load_outbox();

bool move_to_sent(const std::string& mail_id);

bool save_to_inbox(const MailMessage& mail);

bool save_to_relay(const MailMessage& mail);

MailReceipt generate_receipt(
    const MailMessage& mail,
    const std::string& receiver_node_id,
    const std::string& status = "received");

bool save_receipt(const MailReceipt& receipt);

std::string mail_to_json(const MailMessage& mail);

MailMessage mail_from_json(const std::string& json);

std::string receipt_to_json(const MailReceipt& receipt);

MailReceipt receipt_from_json(const std::string& json);

std::vector<MailMessage> load_mail_folder(const std::string& folder);

std::vector<MailReceipt> load_receipts();

std::optional<MailMessage> read_mail(const std::string& id);

std::optional<MailReceipt> read_receipt(const std::string& id);

bool delete_mail_object(const std::string& id);
