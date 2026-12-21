#pragma once
// Double-entry Ledger (architecture §6 "Граница бюджетов").
// Every resource movement is a posting between two accounts; resource creation
// and destruction go through system accounts. Fractional values are thousandths.

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "foundation/result.hpp"

namespace sim::strategy {

using AccountId = std::uint32_t;
using Money = std::int64_t;  // thousandths of a unit
constexpr Money kMoneyUnit = 1000;

enum class Currency : std::uint8_t { Gold = 0, Grain = 1 };

const char* to_string(Currency currency);

struct Account {
    AccountId id = 0;
    std::string key;
    Currency currency = Currency::Gold;
    bool is_system = false;
};

struct Posting {
    Currency currency = Currency::Gold;
    AccountId from = 0;
    AccountId to = 0;
    Money amount_milli = 0;  // always positive
    std::string reason_id;
    std::uint32_t season = 0;
};

class Ledger {
public:
    // Opens a state (non-system) account. Duplicate keys return the existing id.
    AccountId open_account(const std::string& key, Currency currency, bool is_system = false);
    // Returns the shared system account of the currency, opening it on first use.
    AccountId system_account(Currency currency);

    // Transfers `amount_milli` (> 0) from `from` to `to`. Non-system accounts may not go negative
    // (INSUFFICIENT_RESOURCE) unless `allow_overdraft` is set — mandatory expenses (taxes,
    // upkeep, civil rations) may leave the treasury in debt (GDD §05; architecture §6).
    // System accounts may go negative (minting/burning).
    foundation::Status post(Currency currency, AccountId from, AccountId to, Money amount_milli,
                            const std::string& reason_id, std::uint32_t season, bool allow_overdraft = false);

    Money balance(AccountId id) const;
    bool balanced(Currency* bad_currency = nullptr) const;
    // Snapshot restore (after the container checksum and section checks): replaces the balances
    // with a previously encoded vector of the same length. Fails unless the vector is balanced.
    bool restore_balances(const std::vector<Money>& balances);
    const std::vector<Posting>& postings() const { return postings_; }
    const Account& account(AccountId id) const { return accounts_[id]; }
    std::size_t account_count() const { return accounts_.size(); }

private:
    std::vector<Account> accounts_;
    std::vector<Money> balances_;
    std::vector<Posting> postings_;
    std::unordered_map<std::string, AccountId> by_key_;
};

}  // namespace sim::strategy
