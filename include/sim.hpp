#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
namespace dra {
using Time = int64_t; // microseconds
constexpr Time second = 1000000;
constexpr int none = -1;
uint64_t mix(uint64_t x);
double uniform(uint64_t x);
Time us(double seconds);
struct Config {
    std::string scenario="stable", algorithm="wrr", control="none", failure="none", scope="host", service="exponential";
    uint64_t seed=1;
    double duration=300, warmup=30, arrival_rate=600, spike_rate=1600, change_start=100, change_end=200;
    double deadline_ms=1000, attempt_ms=400, network_ms=1, watchdog_s=10, watchdog_timeout_s=1, probe_delay_ms=5, probe_loss=0, probe_slow_probability=0, probe_slow_ms=1500;
    double session_lifetime_s=30, hot_fraction=.1, hot_share=.1, pinned_fraction=.05, unsafe_fraction=.1, immovable_fraction=.1, invalid_fraction=0;
    double slow_factor=.25, bounded_epsilon=.25, report_interval_ms=100, report_delay_ms=5, report_validity_s=1, loss_fraction=.25, rate_limit=250, burst=5, sample_s=1;
    int pools=1, session_slots=1000, retries=0, failed_server=0, recovery_checks=1, vnodes=64, local_limit=100, pool_limit=400, report_threshold=80, unsupported_every=0, server_queue_limit=0;
    std::vector<double> rates{300,300,300,300};
    std::vector<int> weights{};
    bool sessions=true, timeline=true, invariant_checks=false, request_trace=false;
    static Config read(const std::filesystem::path& path, const std::vector<std::string>& overrides);
    void validate() const;
    void write(std::ostream& out) const;
};
struct Bucket {
    double tokens=0, rate=0, capacity=0; Time last=0;
    void reset(Time now,double r,double cap);
    bool available(Time now);
    bool take(Time now);
};
struct Candidate { int id; int weight; int outstanding; int sessions; };
class Balancer {
    std::string mode_; std::vector<int64_t> current_; std::map<uint64_t,int> ring_; std::mt19937_64 rng_; double epsilon_;
public:
    Balancer(const Config& cfg,const std::vector<int>& weights);
    int choose(uint64_t key,const std::vector<Candidate>& candidates,int active_total,int available_total);
};
enum class Outcome { Open, Success, Rejected, Error, Timeout };
enum class EventKind { Failure, Recovery, SlowStart, SlowEnd, ServiceDone, Response, BusyResponse, ProbeResponse, Report, ProbeTimeout, AttemptTimeout, Deadline, SessionEnd, Arrival, Probe, ReportTick, Sample };
struct Event { Time t; EventKind kind; uint64_t seq; size_t id=0; int server=none; int attempt=0; uint64_t generation=0; };
struct EventLater { bool operator()(const Event& a,const Event& b) const; };
struct Request { Time arrival, deadline; uint64_t session; int pool, host; uint32_t application_id, realm_id; bool retry_safe,migratable,invalid; double work; };
struct Attempt { int server=none; bool tracked=false; bool sent=false; Time sent_at=0; bool answered=false; };
struct Transaction { Outcome outcome=Outcome::Open; int count=0; std::array<Attempt,2> attempts{}; Time finished_at=-1; };
struct Job { size_t request; int attempt; };
struct ReportState { Time until=0; uint64_t seq=0; Bucket bucket; };
struct Server {
    double rate, current_rate; int weight,pool; bool alive=true, connected=true, observed=true, supports=true;
    int recovery_success=0, outstanding=0, active_sessions=0;
    uint64_t epoch=0, probe_id=0, pending_probe=0, report_seq=0;
    std::optional<Job> busy; std::deque<Job> queue; ReportState report;
    uint64_t received=0, completed=0, discarded=0, busy_replies=0;
    double measure_busy_area=0, measure_queue_area=0, sample_busy_area=0; int peak_queue=0;
    Time failure_at=-1; bool awaiting_detection=false;
    int physical() const { return static_cast<int>(queue.size())+(busy?1:0); }
};
struct Session { int server; int pool; };
struct Metrics {
    uint64_t trace_hash=0,total=0,success=0,rejected=0,errors=0,timeouts=0,attempts=0,retries=0,late_responses=0,late_requests=0,duplicate_responses=0,busy_responses=0;
    uint64_t routing_errors=0,overload_rejects=0,no_candidate=0,session_reassignments=0,session_violations=0,assignments=0,failed_sends=0,discarded_work=0;
    uint64_t failures=0,detected=0,false_exclusions=0,probes=0,reports=0; int peak_queue=0;
    double queue_area=0,system_area=0,busy_area=0; std::vector<double> latencies, detection;
};
class Simulator {
    Config c; Time now=0,end=0,measure_start=0; uint64_t seq=0; std::priority_queue<Event,std::vector<Event>,EventLater> events;
    std::vector<Request> requests; std::vector<Transaction> tx; std::vector<uint8_t> late_seen;
    std::vector<Server> servers; std::vector<ReportState> pool_reports; std::vector<uint64_t> pool_report_seq;
    std::vector<int> pool_active; std::unordered_map<uint64_t,Session> bindings; Balancer balancer; Metrics m;
    std::ofstream timeline, transitions; Time last_sample=0; std::vector<uint64_t> prev_received,prev_completed;
    uint64_t arrivals_interval=0, successful_interval=0,rejected_interval=0,error_interval=0,timeout_interval=0,retry_interval=0;
    void schedule(Time t,EventKind kind,size_t id=0,int server=none,int attempt=0,uint64_t gen=0);
    void generate(); void advance(Time t); void process(const Event& e); bool measured(size_t id) const;
    void route(size_t id,bool retry); bool eligible(int s); bool pool_allowed(int p); bool control_allowed(int s,size_t id,int attempt);
    bool local(int s) const; void bind(size_t id,int server); void send(size_t id,int s); void start_service(int s);
    void release(size_t id,int a); void finish(size_t id,Outcome o); void try_retry(size_t id);
    void exclude(int s); void fail(int s); void recover(int s); void probe(int s); void report_tick(); void apply_report(const Event& e);
    void sample(); void verify() const; void log(const std::string& kind,int server,double value=0);
public:
    explicit Simulator(Config cfg);
    Metrics run(const std::filesystem::path& out);
};
double percentile(std::vector<double> values,double p);
}
