#!/usr/bin/env ruby
# Bank ledger and analytics for the Ruby -> C++20 profile.
#
# Exercises: classes with attr_reader, modules/mixins (Comparable), blocks and
# iterators (each, each_with_index, map, select, reject, inject/reduce,
# each_with_object, group_by, sort_by), hashes with string and symbol keys,
# symbols, ranges, yield, string formatting, nil handling and Ruby's
# floor-toward-negative-infinity integer division and modulo.

require 'set'

module Ledger
  Entry = Struct.new(:kind, :amount)

  class Account
    include Comparable
    attr_reader :owner, :balance

    def initialize(owner, balance = 0)
      @owner = owner
      @balance = balance
      @history = []
    end

    def deposit(amount)
      raise ArgumentError, "amount must be positive" unless amount.positive?

      @balance += amount
      @history << Entry.new(:deposit, amount)
      self
    end

    def withdraw(amount)
      if amount > @balance
        @history << Entry.new(:rejected, amount)
        return false
      end
      @balance -= amount
      @history << Entry.new(:withdraw, amount)
      true
    end

    def each_entry
      return enum_for(:each_entry) unless block_given?

      @history.each { |entry| yield entry }
    end

    def statement
      each_entry.map { |e| "#{e.kind.to_s.ljust(9)} #{e.amount}" }
    end

    def <=>(other)
      balance <=> other.balance
    end
  end
end

accounts = {
  "alice" => Ledger::Account.new("Alice", 100),
  "bob" => Ledger::Account.new("Bob"),
  "carol" => Ledger::Account.new("Carol", 40)
}

accounts["alice"].deposit(50).deposit(25)
accounts["alice"].withdraw(500)
accounts["alice"].withdraw(30)
accounts["bob"].deposit(10)
accounts["carol"].withdraw(15)

begin
  accounts["bob"].deposit(-5)
rescue ArgumentError => e
  puts "error: #{e.message}"
end

accounts.each do |key, account|
  puts "== #{account.owner} (#{key}) =="
  puts account.statement
  puts "Balance: #{account.balance}"
end

richest = accounts.values.max
puts "Richest: #{richest.owner}"
puts "By balance: #{accounts.values.sort.map(&:owner).join(' < ')}"

evens = (1..10).select(&:even?).map { |n| n * n }
puts "Even squares: #{evens.join(', ')}"
puts "Sum: #{evens.sum}"
puts "Product of 1..6: #{(1..6).inject(:*)}"
puts "Reduce with seed: #{[3, 5, 7].reduce(100) { |acc, n| acc - n }}"
puts "Empty sum: #{[].sum}, empty max: #{[].max.inspect}"

totals = Hash.new(0)
%w[apple banana avocado cherry blueberry].each { |w| totals[w[0].to_sym] += w.length }
puts totals.map { |letter, len| "#{letter}=#{len}" }.join(' ')
puts totals.key?(:a), totals.fetch(:z, 'none'), totals[:z]

grouped = (1..12).group_by { |n| n % 3 }
grouped.each_pair { |rem, nums| puts "mod #{rem}: #{nums.inspect}" }
counts = %w[a b a c b a].each_with_object(Hash.new(0)) { |s, h| h[s] += 1 }
puts counts.sort_by { |k, v| [-v, k] }.map { |k, v| "#{k}:#{v}" }.join(', ')

puts [[7, 2], [-7, 2], [7, -2], [-7, -2]].map { |a, b| "#{a / b},#{a % b}" }.join(' ')

letters = %w[d a c a b d]
puts letters.uniq.inspect, letters.to_set.size, letters.reject { |l| l == 'a' }.inspect
puts letters[-1], letters[1..3].inspect, letters.first(2).inspect, letters.last(10).inspect

3.times { |i| print i, (i < 2 ? '-' : "\n") }
puts letters.each_with_index.select { |_, i| i.even? }.map { |l, i| "#{i}#{l}" }.join(' ')
nickname = nil
puts "Nickname: #{nickname || 'none'} (#{nickname&.upcase.inspect})"
