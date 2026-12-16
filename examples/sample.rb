#!/usr/bin/env ruby
# Bank account ledger: exercises classes, blocks, hashes, ranges and interpolation.

class Account
  attr_reader :owner, :balance

  def initialize(owner, balance = 0)
    @owner = owner
    @balance = balance
    @history = []
  end

  def deposit(amount)
    raise ArgumentError, "amount must be positive" unless amount.positive?

    @balance += amount
    @history << [:deposit, amount]
    self
  end

  def withdraw(amount)
    if amount > @balance
      @history << [:rejected, amount]
      return false
    end
    @balance -= amount
    @history << [:withdraw, amount]
    true
  end

  def statement
    @history.map { |kind, amount| "#{kind.to_s.ljust(9)} #{amount}" }
  end
end

accounts = {
  "alice" => Account.new("Alice", 100),
  "bob" => Account.new("Bob")
}

accounts["alice"].deposit(50).deposit(25)
accounts["alice"].withdraw(500)
accounts["alice"].withdraw(30)
accounts["bob"].deposit(10)

accounts.each do |key, account|
  puts "== #{account.owner} (#{key}) =="
  puts account.statement
  puts "Balance: #{account.balance}"
end

evens = (1..10).select(&:even?).map { |n| n * n }
puts "Even squares: #{evens.join(', ')}"
puts "Sum: #{evens.sum}"
