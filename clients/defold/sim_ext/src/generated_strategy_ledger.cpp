#include "strategy/ledger.hpp"

#include "foundation/fixed.hpp"

namespace sim::strategy {

using foundation::ErrorCode;
using foundation::Status;

const char* to_string(Currency currency) {
    switch (currency) {
        case Currency::Gold: return "gold";
        case Currency::Grain: return "grain";
    }
    return "?";
}

AccountId Ledger::open_account(const std::string& key, Currency currency, bool is_system) {
    auto it = by_key_.find(key);
    if (it != by_key_.end()) return it->second;
    const AccountId id = static_cast<AccountId>(accounts_.size());
    accounts_.push_back(Account{id, key, currency, is_system});
    balances_.push_back(0);
    by_key_[key] = id;
    return id;
}

AccountId Ledger::system_account(Currency currency) {
    const std::string key = std::string("system:") + to_string(currency);
    auto it = by_key_.find(key);
    if (it != by_key_.end()) return it->second;
    return open_account(key, currency, true);
}

Status Ledger::post(Currency currency, AccountId from, AccountId to, Money amount_milli,
                    const std::string& reason_id, std::uint32_t season, bool allow_overdraft) {
    if (amount_milli <= 0) {
        return Status::err(foundation::make_error(ErrorCode::InvalidArgument, "amount", "non_positive_posting", ""));
    }
    if (from >= accounts_.size() || to >= accounts_.size()) {
        return Status::err(foundation::make_error(ErrorCode::InvalidReference, "account", "unknown_account", ""));
    }
    if (from == to) {
        return Status::err(foundation::make_error(ErrorCode::InvalidArgument, "account", "self_transfer", ""));
    }
    const Account& a = accounts_[from];
    const Account& b = accounts_[to];
    if (a.currency != currency || b.currency != currency) {
        return Status::err(foundation::make_error(ErrorCode::InvalidArgument, "currency", "currency_mismatch", ""));
    }
    if (!a.is_system && !allow_overdraft && balances_[from] < amount_milli) {
        return Status::err(foundation::make_error(ErrorCode::InsufficientResource, "from", "insufficient_funds",
                                                  a.key + " has " + std::to_string(balances_[from])));
    }
    balances_[from] -= amount_milli;
    balances_[to] += amount_milli;
    postings_.push_back(Posting{currency, from, to, amount_milli, reason_id, season});
    return Status::success();
}

Money Ledger::balance(AccountId id) const {
    if (id >= balances_.size()) return 0;
    return balances_[id];
}

bool Ledger::balanced(Currency* bad_currency) const {
    for (Currency c : {Currency::Gold, Currency::Grain}) {
        Money sum = 0;
        for (AccountId i = 0; i < accounts_.size(); ++i) {
            if (accounts_[i].currency == c) sum += balances_[i];
        }
        if (sum != 0) {
            if (bad_currency) *bad_currency = c;
            return false;
        }
    }
    return true;
}

bool Ledger::restore_balances(const std::vector<Money>& balances) {
    if (balances.size() != accounts_.size()) return false;
    for (Currency c : {Currency::Gold, Currency::Grain}) {
        Money sum = 0;
        for (std::size_t i = 0; i < accounts_.size(); ++i) {
            if (accounts_[i].currency == c) sum += balances[i];
        }
        if (sum != 0) return false;
    }
    balances_ = balances;
    postings_.clear();
    return true;
}

}  // namespace sim::strategy
