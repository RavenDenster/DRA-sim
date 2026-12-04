#include "sim.hpp"
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <stdexcept>
namespace dra {
    uint64_t mix(uint64_t x) {
        x+=0x9e3779b97f4a7c15ULL;
        x=(x^(x>>30))*0xbf58476d1ce4e5b9ULL;
        x=(x^(x>>27))*0x94d049bb133111ebULL;
        return x^(x>>31);
    }
    double uniform(uint64_t x) {
        return (static_cast<double>(mix(x)>>11)+.5)*0x1.0p-53;
    }
    Time us(double s) {
        return static_cast<Time>(std::llround(s*second));
    }
    static std::string trim(std::string s) {
        auto a=s.find_first_not_of(" \t\r\n");
        if(a==std::string::npos)return {
        };
        return s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);
    }
    static double number(const std::string& s) {
        size_t n=0;
        double v=std::stod(s,&n);
        if(n!=s.size()||!std::isfinite(v))throw std::runtime_error("Invalid number: "+s);
        return v;
    }
    static int integer(const std::string& s) {
        size_t n=0;
        int v=std::stoi(s,&n);
        if(n!=s.size())throw std::runtime_error("Invalid integer: "+s);
        return v;
    }
    static bool boolean(const std::string& s) {
        if(s=="true"||s=="1")return true;
        if(s=="false"||s=="0")return false;
        throw std::runtime_error("Invalid boolean: "+s);
    }
    static std::vector<std::string> split(std::string s) {
        std::vector<std::string> v;
        std::stringstream ss(s);
        std::string x;
        while(std::getline(ss,x,','))v.push_back(trim(x));
        return v;
    }
    Config Config::read(const std::filesystem::path& path,const std::vector<std::string>& overrides) {
        Config c;
        auto set=[&](std::string line) {
            line=trim(line.substr(0,line.find('#')));
            if(line.empty())return;
            auto p=line.find('=');
            if(p==std::string::npos)throw std::runtime_error("Expected key=value: "+line);
            auto k=trim(line.substr(0,p)),v=trim(line.substr(p+1));
#define STR(x) if(k==#x){c.x=v;return;}
#define NUM(x) if(k==#x){c.x=number(v);return;}
#define INT(x) if(k==#x){c.x=integer(v);return;}
#define BOOL(x) if(k==#x){c.x=boolean(v);return;}
            STR(scenario) STR(algorithm) STR(control) STR(failure) STR(scope) STR(service)
            NUM(duration) NUM(warmup) NUM(arrival_rate) NUM(spike_rate) NUM(change_start) NUM(change_end) NUM(deadline_ms) NUM(attempt_ms) NUM(network_ms) NUM(watchdog_s) NUM(watchdog_timeout_s) NUM(probe_delay_ms) NUM(probe_loss) NUM(probe_slow_probability) NUM(probe_slow_ms) NUM(session_lifetime_s) NUM(hot_fraction) NUM(hot_share) NUM(pinned_fraction) NUM(unsafe_fraction) NUM(immovable_fraction) NUM(invalid_fraction) NUM(slow_factor) NUM(bounded_epsilon) NUM(report_interval_ms) NUM(report_delay_ms) NUM(report_validity_s) NUM(loss_fraction) NUM(rate_limit) NUM(burst) NUM(sample_s)
            INT(pools) INT(session_slots) INT(retries) INT(failed_server) INT(recovery_checks) INT(vnodes) INT(local_limit) INT(pool_limit) INT(report_threshold) INT(unsupported_every) INT(server_queue_limit)
            BOOL(sessions) BOOL(timeline) BOOL(invariant_checks) BOOL(request_trace)
#undef STR
#undef NUM
#undef INT
#undef BOOL
            if(k=="seed") {
                size_t n=0;
                if(v.empty()||v[0]=='-')throw std::runtime_error("Invalid seed");
                c.seed=std::stoull(v,&n);
                if(n!=v.size())throw std::runtime_error("Invalid seed");
                return;
            }
            if(k=="rates") {
                c.rates.clear();
                for(auto& x:split(v))c.rates.push_back(number(x));
                return;
            }
            if(k=="weights") {
                c.weights.clear();
                for(auto& x:split(v))c.weights.push_back(integer(x));
                return;
            }
            throw std::runtime_error("Unknown config key: "+k);
        };
        if(!path.empty()) {
            std::ifstream in(path);
            if(!in)throw std::runtime_error("Cannot open config: "+path.string());
            std::string line;
            while(std::getline(in,line))set(line);
        }
        for(auto& x:overrides)set(x);
        c.validate();
        return c;
    }
    void Config::validate() const {
        auto in=[](const std::string& s,std::initializer_list<std::string> xs) {
            return std::find(xs.begin(),xs.end(),s)!=xs.end();
        };
        auto require=[](bool b,const char* s) {
            if(!b)throw std::runtime_error(s);
        };
        require(in(algorithm, {
            "wrr","lor","p2c","ch","bounded"
        }),"Unknown algorithm");
        require(in(control, {
            "none","admission","loss","rate"
        }),"Unknown control");
        require(in(failure, {
            "none","crash","hang","slow"
        }),"Unknown failure");
        require(in(scope, {
            "host","realm"
        }),"Unknown scope");
        require(in(service, {
            "exponential","constant"
        }),"Unknown service");
        require(duration>=.000001&&duration<=86400&&warmup>=0&&warmup<duration,"Invalid duration/warmup");
        require(arrival_rate>=0&&spike_rate>=0&&arrival_rate<=100000&&spike_rate<=100000,"Invalid arrival rate");
        require(duration*std::max(arrival_rate,spike_rate)<=20000000,"Trace exceeds safety limit (20 million expected arrivals)");
        require(change_start>=0&&change_end>change_start,"Invalid change interval");
        if(failure!="none"||scenario=="spike")require(change_end<=duration,"Failure/spike interval must fit duration");
        require(rates.size()>0&&rates.size()<=128&&pools>=1&&pools<=16,"Invalid server/pool count");
        for(auto r:rates)require(r>=.01&&r<=100000,"Invalid server rate");
        require(weights.empty()||weights.size()==rates.size(),"weights must match rates");
        for(auto w:weights)require(w>0&&w<=1000,"Invalid weight");
        require(failed_server>=0&&failed_server<int(rates.size())*pools,"Invalid failed_server");
        require((deadline_ms==0||deadline_ms>=.001)&&deadline_ms<=86400000&&attempt_ms>=.001&&network_ms>=0,"Invalid request timing");
        require(retries>=0&&retries<=1,"retries must be 0 or 1");
        if(retries)require(deadline_ms>attempt_ms,"Retry requires deadline_ms > attempt_ms");
        if(deadline_ms==0)require(failure=="none"&&control=="none"&&probe_loss==0&&probe_slow_probability==0&&server_queue_limit==0&&probe_delay_ms/1000<=watchdog_timeout_s,"Unlimited deadline only for no-failure/no-control validation");
        require(watchdog_s>watchdog_timeout_s&&watchdog_timeout_s>=.000001&&probe_delay_ms>=0&&probe_slow_ms>=0&&recovery_checks>=1,"Invalid watchdog parameters");
        require(algorithm!="bounded"||sessions,"Bounded strategy requires sessions");
        require(session_lifetime_s>=.000001&&session_slots>=1&&session_slots<=10000000&&vnodes>=1&&vnodes<=1024&&bounded_epsilon>=0&&bounded_epsilon<=10,"Invalid session/hash parameters");
        for(double f: {
            hot_fraction,hot_share,pinned_fraction,unsafe_fraction,immovable_fraction,invalid_fraction,probe_loss,probe_slow_probability,loss_fraction
        })require(f>=0&&f<=1,"Fraction outside [0,1]");
        require(slow_factor>0&&slow_factor<=1,"Invalid slow_factor");
        require(local_limit>0&&pool_limit>0&&report_threshold>0&&unsupported_every>=0&&server_queue_limit>=0&&report_interval_ms>=.001&&report_delay_ms>=0&&report_validity_s>=.000001&&rate_limit>=0&&burst>=1&&sample_s>=.000001,"Invalid overload/sample parameters");
        require(scenario.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos&&!scenario.empty(),"Invalid scenario name");
    }
    void Config::write(std::ostream& out) const {
        out << std::setprecision(17) << std::boolalpha;
#define WRITE(x) out << #x << '=' << x << '\n';
        WRITE(scenario) WRITE(algorithm) WRITE(control) WRITE(failure) WRITE(scope) WRITE(service) WRITE(seed)
        WRITE(duration) WRITE(warmup) WRITE(arrival_rate) WRITE(spike_rate) WRITE(change_start) WRITE(change_end)
        WRITE(deadline_ms) WRITE(attempt_ms) WRITE(network_ms) WRITE(watchdog_s) WRITE(watchdog_timeout_s)
        WRITE(probe_delay_ms) WRITE(probe_loss) WRITE(probe_slow_probability) WRITE(probe_slow_ms)
        WRITE(session_lifetime_s) WRITE(hot_fraction) WRITE(hot_share) WRITE(pinned_fraction) WRITE(unsafe_fraction)
        WRITE(immovable_fraction) WRITE(invalid_fraction) WRITE(slow_factor) WRITE(bounded_epsilon)
        WRITE(report_interval_ms) WRITE(report_delay_ms) WRITE(report_validity_s) WRITE(loss_fraction) WRITE(rate_limit)
        WRITE(burst) WRITE(sample_s) WRITE(pools) WRITE(session_slots) WRITE(retries) WRITE(failed_server)
        WRITE(recovery_checks) WRITE(vnodes) WRITE(local_limit) WRITE(pool_limit) WRITE(report_threshold) WRITE(unsupported_every) WRITE(server_queue_limit)
        WRITE(sessions) WRITE(timeline) WRITE(invariant_checks) WRITE(request_trace)
#undef WRITE
        out << "rates=";
        for(size_t i=0;i<rates.size();++i) out << (i?",":"") << rates[i];
        out << '\n';
        if(!weights.empty()) {
            out << "weights=";
            for(size_t i=0;i<weights.size();++i)out << (i?",":"") << weights[i];
            out << '\n';
        }
    }
    void Bucket::reset(Time now,double r,double cap) {
        rate=r;
        capacity=cap;
        tokens=cap;
        last=now;
    }
    bool Bucket::available(Time now) {
        tokens=std::min(capacity,tokens+rate*double(now-last)/second);
        last=now;
        return rate>0&&tokens+1e-10>=1;
    }
    bool Bucket::take(Time now) {
        if(!available(now))return false;
        tokens=std::max(0.,tokens-1);
        return true;
    }
    Balancer::Balancer(const Config& cfg,const std::vector<int>& weights):mode_(cfg.algorithm),current_(weights.size()),rng_(mix(cfg.seed^0xb4a1)),epsilon_(cfg.bounded_epsilon) {
        if(mode_=="ch"||mode_=="bounded")for(size_t i=0;i<weights.size();++i)for(int j=0;j<cfg.vnodes;++j) {
            auto h=mix((uint64_t(i)<<32)|uint32_t(j));
            while(ring_.count(h))++h;
            ring_[h]=int(i);
        }
    }
    int Balancer::choose(uint64_t key,const std::vector<Candidate>& cs,int active_total,int available_total) {
        if(cs.empty())return none;
        if(mode_=="wrr") {
            int64_t sum=0,best=std::numeric_limits<int64_t>::min();
            int id=none;
            for(auto& s:cs) {
                current_.at(s.id)+=s.weight;
                sum+=s.weight;
                if(current_[s.id]>best) {
                    best=current_[s.id];
                    id=s.id;
                }
            }
            current_[id]-=sum;
            return id;
        }
        auto less=[](const Candidate& a,const Candidate& b) {
            return a.outstanding!=b.outstanding?a.outstanding<b.outstanding:a.id<b.id;
        };
        if(mode_=="lor")return std::min_element(cs.begin(),cs.end(),less)->id;
        if(mode_=="p2c") {
            if(cs.size()==1)return cs[0].id;
            size_t a=rng_()%cs.size(),b=rng_()%(cs.size()-1);
            if(b>=a)++b;
            return less(cs[a],cs[b])?cs[a].id:cs[b].id;
        }
        int cap=std::max(1,int(std::ceil((1+epsilon_)*(active_total+1)/std::max(1,available_total))));
        auto i=ring_.lower_bound(mix(key));
        if(i==ring_.end())i=ring_.begin();
        auto start=i;
        do {
            for(auto& s:cs)if(s.id==i->second&&(mode_=="ch"||s.sessions<cap))return s.id;
            if(++i==ring_.end())i=ring_.begin();
        }
        while(i!=start);
        return none;
    }
    bool EventLater::operator()(const Event& a,const Event& b)const {
        if(a.t!=b.t)return a.t>b.t;
        if(a.kind!=b.kind)return int(a.kind)>int(b.kind);
        return a.seq>b.seq;
    }
    double percentile(std::vector<double> v,double p) {
        if(v.empty())return std::numeric_limits<double>::quiet_NaN();
        std::sort(v.begin(),v.end());
        return v[std::max<size_t>(1,size_t(std::ceil(p*v.size())))-1];
    }
    static std::vector<int> weights(const Config& c) {
        std::vector<int> w;
        for(int p=0;p<c.pools;++p)for(size_t j=0;j<c.rates.size();++j)w.push_back(c.weights.empty()?std::max(1,int(std::round(c.rates[j]/ *std::min_element(c.rates.begin(),c.rates.end())*10))):c.weights[j]);
        return w;
    }
    Simulator::Simulator(Config cfg):c(std::move(cfg)),end(us(c.duration)),measure_start(us(c.warmup)),pool_reports(c.pools),pool_report_seq(c.pools),pool_active(c.pools),balancer(c,weights(c)) {
        c.validate();
        auto w=weights(c);
        for(int p=0;p<c.pools;++p)for(size_t j=0;j<c.rates.size();++j) {
            Server s {
            };
            s.rate=s.current_rate=c.rates[j];
            s.weight=w[servers.size()];
            s.pool=p;
            s.supports=c.unsupported_every==0||(servers.size()+1)%c.unsupported_every!=0;
            servers.push_back(std::move(s));
        }
        prev_received.resize(servers.size());
        prev_completed.resize(servers.size());
    }
    void Simulator::schedule(Time t,EventKind k,size_t id,int s,int a,uint64_t g) {
        if(t<now)throw std::logic_error("Event in past");
        events.push( {
            t,k,seq++,id,s,a,g
        });
    }
    bool Simulator::measured(size_t id)const {
        return requests[id].arrival>=measure_start&&requests[id].arrival<end;
    }
    void Simulator::generate() {
        std::mt19937_64 rng(mix(c.seed^0x1234));
        auto draw=[&]() {
            return (double(rng()>>11)+.5)*0x1.0p-53;
        };
        std::vector<std::pair<Time,double>> segments {
            {
                0,c.arrival_rate
            }
        };
        if(c.scenario=="spike") {
            if(c.change_start==0)segments[0].second=c.spike_rate;
            else segments.push_back( {
                us(c.change_start),c.spike_rate
            });
            segments.push_back( {
                us(c.change_end),c.arrival_rate
            });
        }
        segments.push_back( {
            end,0
        });
        uint64_t id=0;
        for(size_t j=0;j+1<segments.size();++j) {
            auto [t,lambda]=segments[j];
            if(lambda<=0)continue;
            while(true) {
                t+=std::max<Time>(1,us(-std::log(draw())/lambda));
                if(t>=segments[j+1].first)break;
                int pool=int(rng()%c.pools);
                int hot=std::max(0,std::min(c.session_slots,int(std::round(c.session_slots*c.hot_fraction))));
                int slot=(hot==0||hot==c.session_slots)?int(rng()%c.session_slots):((draw()<c.hot_share)?int(rng()%hot):hot+int(rng()%(c.session_slots-hot)));
                uint64_t session=c.sessions?((uint64_t(t/us(c.session_lifetime_s))*c.pools+pool)*c.session_slots+slot):id;
                uint64_t key=mix(session^mix(c.seed));
                int host=uniform(key^1)<c.pinned_fraction?pool*int(c.rates.size())+int(mix(key^2)%c.rates.size()):none;
                double work=c.service=="constant"?1:-std::log(uniform(id^mix(c.seed^0x5678)));
                Time deadline=c.deadline_ms==0?std::numeric_limits<Time>::max()/4:t+us(c.deadline_ms/1000);
                bool invalid=uniform(id^mix(c.seed^0x9999))<c.invalid_fraction;
                requests.push_back( {
                    t,deadline,session,pool,host,invalid?0u:uint32_t(16777251+pool),uint32_t(pool+1),uniform(key^3)>=c.unsafe_fraction,uniform(key^4)>=c.immovable_fraction,invalid,work
                });
                const auto& req=requests.back();
                // The digest covers all generated request fields including intrinsic service work.
                uint64_t work_bits=0;
                static_assert(sizeof(work_bits)==sizeof(work), "64-bit double required");
                std::memcpy(&work_bits,&work,sizeof(work_bits));
                m.trace_hash=mix(m.trace_hash^mix(id)^mix(uint64_t(t))^mix(uint64_t(deadline)));
                m.trace_hash=mix(m.trace_hash^mix(session)^mix(uint64_t(host+1))^mix(uint64_t(pool)));
                m.trace_hash=mix(m.trace_hash^mix(req.application_id)^mix(req.realm_id)^mix(work_bits)^mix((req.retry_safe?1:0)|(req.migratable?2:0)|(req.invalid?4:0)));
                ++id;
            }
        }
        tx.resize(requests.size());
        late_seen.resize(requests.size());
        if(!requests.empty())schedule(requests[0].arrival,EventKind::Arrival,0);
    }
    void Simulator::advance(Time t) {
        if(t<now)throw std::logic_error("Clock went backwards");
        double dt=double(std::max<Time>(0,std::min(t,end)-std::max(now,measure_start)))/second;
        if(dt>0) {
            for(auto& s:servers) {
                s.peak_queue=std::max(s.peak_queue,int(s.queue.size()));
                m.peak_queue=std::max(m.peak_queue,s.peak_queue);
                s.measure_queue_area+=dt*s.queue.size();
                s.measure_busy_area+=dt*(s.busy?1:0);
                m.queue_area+=dt*s.queue.size();
                m.system_area+=dt*s.physical();
                m.busy_area+=dt*(s.busy?1:0);
            }
        }
        if(c.timeline) {
            double interval=double(std::max<Time>(0,std::min(t,end)-std::min(now,end)))/second;
            if(interval>0)for(auto& s:servers)if(s.busy)s.sample_busy_area+=interval;
        }
        now=t;
    }
    bool Simulator::local(int s)const {
        if(c.control=="admission")return true;
        if(c.control!="loss"&&c.control!="rate")return false;
        if(!servers[s].supports)return true;
        if(c.scope=="realm")for(const auto& v:servers)if(v.pool==servers[s].pool&&!v.supports)return true;
        return false;
    }
    bool Simulator::pool_allowed(int p) {
        if(c.control=="admission") {
            int n=0;
            for(auto& s:servers)if(s.pool==p)n+=s.outstanding;
            if(n>=c.pool_limit)return false;
        }
        if(c.scope=="realm"&&(c.control=="loss"||c.control=="rate")) {
            int n=0;
            bool fallback=false;
            for(size_t i=0;i<servers.size();++i)if(servers[i].pool==p) {
                n+=servers[i].outstanding;
                fallback|=local(int(i));
            }
            if(fallback&&n>=c.pool_limit)return false;
        }
        auto& r=pool_reports[p];
        return !(c.control=="rate"&&r.until>now&&!r.bucket.available(now));
    }
    bool Simulator::eligible(int id) {
        auto& s=servers[id];
        if(!s.observed)return false;
        if(local(id)&&s.outstanding>=c.local_limit)return false;
        if(c.control=="rate"&&s.report.until>now&&!s.report.bucket.available(now))return false;
        return true;
    }
    bool Simulator::control_allowed(int s,size_t id,int attempt) {
        auto& host=servers[s].report;
        auto& pool=pool_reports[servers[s].pool];
        if(c.control=="loss"&&(host.until>now||pool.until>now)) {
            if(uniform(mix(c.seed^0xaaff)^mix(id*2+attempt))<c.loss_fraction)return false;
        }
        if(c.control=="rate") {
            if(host.until>now&&!host.bucket.available(now))return false;
            if(pool.until>now&&!pool.bucket.available(now))return false;
            if(host.until>now)host.bucket.take(now);
            if(pool.until>now)pool.bucket.take(now);
        }
        return true;
    }
    void Simulator::bind(size_t id,int s) {
        if(!c.sessions)return;
        auto& r=requests[id];
        auto it=bindings.find(r.session);
        if(it!=bindings.end()) {
            if(it->second.server==s)return;
            --servers[it->second.server].active_sessions;
            if(measured(id))++m.session_reassignments;
            it->second.server=s;
        } else {
            bindings.emplace(r.session,Session {
                s,r.pool
            });
            ++pool_active[r.pool];
            Time expiry=(r.arrival/us(c.session_lifetime_s)+1)*us(c.session_lifetime_s)+us(c.deadline_ms/1000);
            schedule(std::max(now,expiry),EventKind::SessionEnd,r.session);
        }
        ++servers[s].active_sessions;
        if(measured(id))++m.assignments;
    }
    // Routing decisions depend on observed (not actual) health. The same session
    // table and admissibility rules are shared by all five strategies.
    void Simulator::route(size_t id,bool retry) {
        auto& r=requests[id];
        auto& tr=tx[id];
        if(tr.outcome!=Outcome::Open)return;
        auto reject=[&](Outcome o) {
            if(!retry)finish(id,o);
        };
        if(r.invalid||r.application_id!=uint32_t(16777251+r.pool)||r.realm_id!=uint32_t(r.pool+1)) {
            if(measured(id))++m.routing_errors;
            reject(Outcome::Error);
            return;
        }
        if(now>=r.deadline)return;
        if(!pool_allowed(r.pool)) {
            reject(Outcome::Rejected);
            return;
        }
        std::vector<Candidate> cs;
        int bound=none;
        auto it=bindings.find(r.session);
        if(c.sessions&&it!=bindings.end())bound=it->second.server;
        bool has_observed=false;
        int available=0;
        int active=0;
        for(size_t i=0;i<servers.size();++i) {
            auto& s=servers[i];
            if(s.pool!=r.pool)continue;
            active+=s.active_sessions;
            if(s.observed)++available;
            if(r.host!=none&&r.host!=int(i))continue;
            if(retry&&tr.attempts[0].server==int(i))continue;
            if(!s.observed)continue;
            has_observed=true;
            if(eligible(int(i)))cs.push_back( {
                int(i),s.weight,s.outstanding,s.active_sessions
            });
        }
        int chosen=none;
        auto exists=[&](int s) {
            return std::any_of(cs.begin(),cs.end(),[&](auto& x) {
                return x.id==s;
            });
        };
        if(bound!=none) {
            if(r.host!=none&&bound!=r.host) {
                if(measured(id))++m.routing_errors;
                reject(Outcome::Error);
                return;
            }
            if(exists(bound))chosen=bound;
            else if(!r.migratable||r.host!=none||(!retry&&servers[bound].observed)) {
                reject(servers[bound].observed?Outcome::Rejected:Outcome::Error);
                return;
            }
        }
        if(chosen==none) {
            if(cs.empty()) {
                if(measured(id)&&!retry)++m.no_candidate;
                reject(has_observed?Outcome::Rejected:Outcome::Error);
                return;
            }
            if(r.host!=none)chosen=cs.front().id;
            else chosen=balancer.choose(r.session,cs,active,available);
            if(chosen==none) {
                reject(Outcome::Rejected);
                return;
            }
        }
        if(!control_allowed(chosen,id,tr.count)) {
            reject(Outcome::Rejected);
            return;
        }
        if(bound!=none&&bound!=chosen&&!r.migratable) {
            if(measured(id))++m.session_violations;
            throw std::logic_error("Invalid migration");
        }
        bind(id,chosen);
        send(id,chosen);
    }
    void Simulator::send(size_t id,int s) {
        auto& tr=tx[id];
        if(tr.count>=2)throw std::logic_error("Attempt overflow");
        const auto& req=requests[id];
        if(servers[s].pool!=req.pool||(req.host!=none&&req.host!=s)||!servers[s].observed)throw std::logic_error("Invalid routing");
        if(c.sessions&&bindings.at(req.session).server!=s)throw std::logic_error("Session binding violation");
        int a=tr.count++;
        tr.attempts[a]= {
            s,true,true,now
        };
        ++servers[s].outstanding;
        if(measured(id)) {
            ++m.attempts;
            if(a)++m.retries;
        }
        if(a)++retry_interval;
        auto& server=servers[s];
        ++server.received;
        if(c.retries&&a==0)schedule(std::min(requests[id].deadline,now+us(c.attempt_ms/1000)),EventKind::AttemptTimeout,id,s,a);
        if(!server.alive) {
            if(measured(id))++m.failed_sends;
            return;
        }
        // Optional physical capacity constraint: a full server returns a busy answer.
        if(c.server_queue_limit>0&&server.physical()>=c.server_queue_limit) {
            ++server.busy_replies;
            schedule(now+us(c.network_ms/1000),EventKind::BusyResponse,id,s,a);
            return;
        }
        server.queue.push_back({id,a});
        start_service(s);
        if(now>=measure_start&&now<end) {
            server.peak_queue=std::max(server.peak_queue,int(server.queue.size()));
            m.peak_queue=std::max(m.peak_queue,server.peak_queue);
        }
    }
    void Simulator::start_service(int s) {
        auto& v=servers[s];
        if(!v.alive||v.busy||v.queue.empty())return;
        v.busy=v.queue.front();
        v.queue.pop_front();
        auto j=*v.busy;
        Time duration=std::max<Time>(1,us(requests[j.request].work/v.current_rate));
        schedule(now+duration,EventKind::ServiceDone,j.request,s,j.attempt,v.epoch);
    }
    // Releasing agent-side state does not cancel server-side work. A late reply
    // can still arrive after the attempt timer or even after the request deadline.
    void Simulator::release(size_t id,int a) {
        auto& t=tx[id].attempts[a];
        if(t.tracked) {
            --servers[t.server].outstanding;
            t.tracked=false;
        }
    }
    void Simulator::finish(size_t id,Outcome o) {
        auto& t=tx[id];
        if(t.outcome!=Outcome::Open)return;
        t.outcome=o;
        t.finished_at=now;
        for(int a=0;a<t.count;++a)release(id,a);
        switch(o) {
            case Outcome::Success:++successful_interval;
            break;
            case Outcome::Rejected:++rejected_interval;
            break;
            case Outcome::Error:++error_interval;
            break;
            case Outcome::Timeout:++timeout_interval;
            break;
            default:break;
        }
        if(!measured(id))return;
        switch(o) {
            case Outcome::Success:++m.success;
            m.latencies.push_back(double(now-requests[id].arrival)/1000);
            break;
            case Outcome::Rejected:++m.rejected;
            ++m.overload_rejects;
            break;
            case Outcome::Error:++m.errors;
            break;
            case Outcome::Timeout:++m.timeouts;
            break;
            default:break;
        }
    }
    void Simulator::try_retry(size_t id) {
        auto& r=requests[id];
        auto& t=tx[id];
        if(t.outcome!=Outcome::Open||!c.retries||t.count!=1||r.host!=none||!r.retry_safe||(c.sessions&&!r.migratable)||now>=r.deadline)return;
        route(id,true);
    }
    void Simulator::log(const std::string& k,int s,double v) {
        if(transitions)transitions<<double(now)/second<<','<<k<<','<<s<<','<<v<<'\n';
    }
    // A health transition invalidates only agent-side tracking. Actual crash/hang
    // invalidates service completions separately via the server generation counter.
    void Simulator::exclude(int s) {
        auto& v=servers[s];
        if(!v.observed)return;
        v.observed=false;
        v.recovery_success=0;
        if(v.awaiting_detection) {
            v.awaiting_detection=false;
            ++m.detected;
            m.detection.push_back(double(now-v.failure_at)/1000);
            log("detected",s,m.detection.back());
        } else if(v.alive) {
            ++m.false_exclusions;
            log("false_exclusion",s);
        }
        for(size_t id=0;id<requests.size();++id) {
            auto& t=tx[id];
            if(t.outcome!=Outcome::Open||t.count==0)continue;
            bool affected=false;
            for(int a=0;a<t.count;++a)if(t.attempts[a].server==s&&t.attempts[a].tracked) {
                release(id,a);
                affected=true;
            }
            if(affected)try_retry(id);
        }
    }
    void Simulator::fail(int s) {
        auto& v=servers[s];
        v.alive=false;
        v.connected=c.failure=="hang";
        v.failure_at=now;
        v.awaiting_detection=v.observed;
        ++m.failures;
        if(!v.observed) {
            ++m.detected;
            m.detection.push_back(0);
            log("already_excluded",s);
        }
        ++v.epoch;
        uint64_t discarded=v.physical();
        v.discarded+=discarded;
        m.discarded_work+=discarded;
        v.busy.reset();
        v.queue.clear();
        log("failure",s);
        if(!v.connected) {
            v.pending_probe=0;
            exclude(s);
        }
    }
    void Simulator::recover(int s) {
        auto& v=servers[s];
        v.alive=true;
        v.connected=true;
        v.current_rate=v.rate;
        if(v.awaiting_detection) {
            v.awaiting_detection=false;
            log("not_detected",s);
        }
        v.recovery_success=0;
        log("recovery",s);
    }
    void Simulator::probe(int s) {
        auto& v=servers[s];
        if(v.pending_probe==0) {
            uint64_t p=++v.probe_id;
            v.pending_probe=p;
            ++m.probes;
            auto key=mix(c.seed^mix((uint64_t(s)<<32)^p));
            if(v.alive&&v.connected&&uniform(key^11)>=c.probe_loss) {
                double d=uniform(key^12)<c.probe_slow_probability?c.probe_slow_ms:c.probe_delay_ms;
                schedule(now+us(d/1000),EventKind::ProbeResponse,0,s,0,p);
            }
            schedule(now+us(c.watchdog_timeout_s),EventKind::ProbeTimeout,0,s,0,p);
        }
        if(now+us(c.watchdog_s)<=end)schedule(now+us(c.watchdog_s),EventKind::Probe,0,s);
    }
    // Reporting-node model: threshold sampled periodically; report delay and
    // validity are independent of the selected loss/rate reaction.
    void Simulator::report_tick() {
        if(c.scope=="host") {
            for(size_t i=0;i<servers.size();++i) {
                auto& s=servers[i];
                if(s.alive&&s.supports&&s.physical()>=c.report_threshold) {
                    schedule(now+us(c.report_delay_ms/1000),EventKind::Report,0,int(i),0,++s.report_seq);
                }
            }
        } else {
            for(int p=0;p<c.pools;++p) {
                int n=0,live=0;
                bool supported=true;
                for(auto& s:servers)if(s.pool==p) {
                    supported&=s.supports;
                    if(s.alive) {
                        ++live;
                        n+=s.physical();
                    }
                }
                if(supported&&live>0&&n>=c.report_threshold*live)schedule(now+us(c.report_delay_ms/1000),EventKind::Report,p,none,live,++pool_report_seq[p]);
            }
        }
        if(now+us(c.report_interval_ms/1000)<=end)schedule(now+us(c.report_interval_ms/1000),EventKind::ReportTick);
    }
    // Refreshing a live report updates the token rate without replenishing the
    // burst allowance; a newly active report initializes its bucket once.
    void Simulator::apply_report(const Event& e) {
        auto& r=e.server==none?pool_reports[e.id]:servers[e.server].report;
        if(e.generation<=r.seq)return;
        if(e.server!=none&&!servers[e.server].alive)return;
        double multiplier=e.server==none?e.attempt:1;
        bool active=r.until>now;
        if(!active)r.bucket.reset(now,c.rate_limit*multiplier,c.burst*multiplier);
        else {
            r.bucket.available(now);
            r.bucket.rate=c.rate_limit*multiplier;
            r.bucket.capacity=c.burst*multiplier;
            r.bucket.tokens=std::min(r.bucket.tokens,r.bucket.capacity);
        }
        r.seq=e.generation;
        r.until=now+us(c.report_validity_s);
        ++m.reports;
        log(e.server==none?"realm_report":"host_report",e.server,e.server==none?double(e.id):double(e.generation));
    }
    void Simulator::sample() {
        if(timeline) {
            for(size_t i=0;i<servers.size();++i) {
                auto& s=servers[i];
                timeline<<double(now)/second<<','<<i<<','<<s.pool<<','<<s.alive<<','<<s.observed<<','<<s.current_rate<<','<<s.queue.size()<<','<<s.outstanding<<','<<s.active_sessions<<','<<s.received-prev_received[i]<<','<<s.completed-prev_completed[i]<<','<<arrivals_interval<<','<<successful_interval<<','<<rejected_interval<<','<<error_interval<<','<<timeout_interval<<','<<retry_interval<<','<<double(now-last_sample)/second<<','<<(now>last_sample?s.sample_busy_area/(double(now-last_sample)/second):0)<<'\n';
                s.sample_busy_area=0;
                prev_received[i]=s.received;
                prev_completed[i]=s.completed;
            }
        }
        last_sample=now;
        arrivals_interval=successful_interval=rejected_interval=error_interval=timeout_interval=retry_interval=0;
        if(now<end)schedule(std::min(end,now+us(c.sample_s)),EventKind::Sample);
    }
    void Simulator::process(const Event& e) {
        switch(e.kind) {
            case EventKind::Arrival: {
                auto id=e.id;
                ++arrivals_interval;
                if(measured(id))++m.total;
                route(id,false);
                if(tx[id].outcome==Outcome::Open&&c.deadline_ms>0)schedule(requests[id].deadline,EventKind::Deadline,id);
                if(id+1<requests.size())schedule(requests[id+1].arrival,EventKind::Arrival,id+1);
                break;
            }
            case EventKind::ServiceDone: {
                auto& s=servers[e.server];
                if(e.generation!=s.epoch||!s.busy||s.busy->request!=e.id||s.busy->attempt!=e.attempt)break;
                s.busy.reset();
                ++s.completed;
                schedule(now+us(c.network_ms/1000),EventKind::Response,e.id,e.server,e.attempt);
                start_service(e.server);
                break;
            }
            case EventKind::Response: {
                auto& t=tx[e.id];
                t.attempts[e.attempt].answered=true;
                release(e.id,e.attempt);
                if(t.outcome==Outcome::Open&&now<=requests[e.id].deadline)finish(e.id,Outcome::Success);
                else if(measured(e.id)) {
                    if(t.outcome==Outcome::Success)++m.duplicate_responses;
                    if(now>requests[e.id].deadline) {
                        ++m.late_responses;
                        if(t.outcome==Outcome::Timeout&&!late_seen[e.id]) {
                            ++m.late_requests;
                            late_seen[e.id]=1;
                        }
                    }
                }
                break;
            }
            case EventKind::BusyResponse: {
                auto& t=tx[e.id];
                t.attempts[e.attempt].answered=true;
                release(e.id,e.attempt);
                if(measured(e.id)) {
                    ++m.busy_responses;
                    if(now>requests[e.id].deadline) {
                        ++m.late_responses;
                        if(t.outcome==Outcome::Timeout&&!late_seen[e.id]) {
                            ++m.late_requests;
                            late_seen[e.id]=1;
                        }
                    }
                }
                if(t.outcome==Outcome::Open&&now<=requests[e.id].deadline) {
                    try_retry(e.id);
                    // A previous timed-out attempt may still return a successful answer.
                    // Finalize a busy outcome only if every sent attempt has actually answered.
                    bool all_answered=true;
                    for(int a=0;a<t.count;++a)all_answered&=t.attempts[a].answered;
                    if(all_answered)finish(e.id,Outcome::Rejected);
                }
                break;
            }
            case EventKind::Deadline:finish(e.id,Outcome::Timeout);
            break;
            case EventKind::AttemptTimeout:if(tx[e.id].outcome==Outcome::Open&&tx[e.id].attempts[e.attempt].tracked) {
                release(e.id,e.attempt);
                try_retry(e.id);
            }
            break;
            case EventKind::Failure:fail(e.server);
            break;
            case EventKind::Recovery:recover(e.server);
            break;
            case EventKind::SlowStart:servers[e.server].current_rate=servers[e.server].rate*c.slow_factor;
            log("slow_start",e.server);
            break;
            case EventKind::SlowEnd:servers[e.server].current_rate=servers[e.server].rate;
            log("slow_end",e.server);
            break;
            case EventKind::Probe:probe(e.server);
            break;
            case EventKind::ProbeResponse: {
                auto& s=servers[e.server];
                if(s.pending_probe!=e.generation)break;
                s.pending_probe=0;
                if(!s.observed&&s.alive&&++s.recovery_success>=c.recovery_checks) {
                    s.observed=true;
                    s.recovery_success=0;
                    log("available",e.server);
                }
                break;
            }
            case EventKind::ProbeTimeout: {
                auto& s=servers[e.server];
                if(s.pending_probe==e.generation) {
                    s.pending_probe=0;
                    s.recovery_success=0;
                    exclude(e.server);
                }
                break;
            }
            case EventKind::ReportTick:report_tick();
            break;
            case EventKind::Report:apply_report(e);
            break;
            case EventKind::SessionEnd: {
                auto it=bindings.find(e.id);
                if(it!=bindings.end()) {
                    --servers[it->second.server].active_sessions;
                    --pool_active[it->second.pool];
                    bindings.erase(it);
                }
                break;
            }
            case EventKind::Sample:sample();
            break;
        }
    }
    void Simulator::verify()const {
        std::vector<int> counts(servers.size()),sessions(servers.size());
        for(auto& t:tx) {
            for(int a=0;a<t.count;++a)if(t.attempts[a].tracked) {
                if(t.outcome!=Outcome::Open)throw std::logic_error("Closed transaction tracked");
                ++counts[t.attempts[a].server];
            }
        }
        for(auto& [key,s]:bindings) {
            (void)key;
            ++sessions[s.server];
        }
        for(size_t i=0;i<servers.size();++i) {
            if(servers[i].outstanding!=counts[i]||servers[i].active_sessions!=sessions[i])throw std::logic_error("Counter mismatch");
        }
    }
    Metrics Simulator::run(const std::filesystem::path& out) {
        std::filesystem::create_directories(out);
        {
            std::ofstream config(out/"effective.cfg");
            if(!config)throw std::runtime_error("Cannot write config");
            c.write(config);
        }
        if(!c.request_trace)std::filesystem::remove(out/"requests.csv");
        if(!c.timeline) {
            std::filesystem::remove(out/"timeline.csv");
            std::filesystem::remove(out/"events.csv");
        }
        std::ofstream summary(out/"summary.csv");
        if(!summary)throw std::runtime_error("Cannot write output");
        if(c.timeline) {
            timeline.open(out/"timeline.csv");
            transitions.open(out/"events.csv");
            if(!timeline||!transitions)throw std::runtime_error("Cannot write timeline");
            timeline<<"time_s,server_id,pool,actual_alive,observed_available,capacity_rps,queue,outstanding,active_sessions,server_received,server_completed,arrivals,success,rejected,errors,timeouts,retries,interval_s,utilization\n";
            transitions<<"time_s,event,server_id,value\n";
        }
        generate();
        if(c.failure!="none") {
            schedule(us(c.change_start),c.failure=="slow"?EventKind::SlowStart:EventKind::Failure,0,c.failed_server);
            schedule(us(c.change_end),c.failure=="slow"?EventKind::SlowEnd:EventKind::Recovery,0,c.failed_server);
        }
        for(size_t s=0;s<servers.size();++s) {
            Time phase=1+Time(uniform(mix(c.seed^0xabc)^s)*us(c.watchdog_s));
            if(phase<=end)schedule(phase,EventKind::Probe,0,int(s));
        }
        if(c.control=="loss"||c.control=="rate")schedule(0,EventKind::ReportTick);
        if(c.timeline)schedule(std::min(end,us(c.sample_s)),EventKind::Sample);
        while(!events.empty()) {
            auto e=events.top();
            events.pop();
            advance(e.t);
            process(e);
            if(c.invariant_checks&&requests.size()<10000)verify();
        }
        advance(std::max(now,end));
        verify();
        if(m.total!=m.success+m.rejected+m.errors+m.timeouts)throw std::logic_error("Unclassified requests");
        if(m.retries>m.total||m.attempts>m.total*2)throw std::logic_error("Attempt count mismatch");
        double elapsed=c.duration-c.warmup;
        std::sort(m.latencies.begin(),m.latencies.end());
        auto q=[&](double p) {
            return m.latencies.empty()?std::numeric_limits<double>::quiet_NaN():m.latencies[std::max<size_t>(1,size_t(std::ceil(p*m.latencies.size())))-1];
        };
        auto mean=[](const std::vector<double>& x) {
            return x.empty()?std::numeric_limits<double>::quiet_NaN():std::accumulate(x.begin(),x.end(),0.)/x.size();
        };
        auto pct=[&](uint64_t x) {
            return m.total?100.*x/m.total:std::numeric_limits<double>::quiet_NaN();
        };
        summary<<"scenario,algorithm,control,seed,trace_hash,arrival_rate,watchdog_s,watchdog_timeout_s,retries_enabled,attempt_ms,scope,unsupported_every,server_queue_limit,failure,duration_s,warmup_s,total,success,rejected,errors,timeouts,success_pct,rejected_pct,error_pct,timeout_pct,goodput,mean_ms,p50_ms,p95_ms,p99_ms,attempts,retries,retries_per_request,late_responses,late_requests,duplicate_responses,busy_responses,failed_sends,discarded_work,routing_errors,no_candidate,session_assignments,session_reassignments,session_violations,failures,detected,undetected,mean_detection_ms,false_exclusions,probes,reports,peak_queue,mean_queue,mean_system,mean_utilization\n";
        summary<<std::setprecision(12)<<c.scenario<<','<<c.algorithm<<','<<c.control<<','<<c.seed<<','<<m.trace_hash<<','<<c.arrival_rate<<','<<c.watchdog_s<<','<<c.watchdog_timeout_s<<','<<c.retries<<','<<c.attempt_ms<<','<<c.scope<<','<<c.unsupported_every<<','<<c.server_queue_limit<<','<<c.failure<<','<<c.duration<<','<<c.warmup<<','<<m.total<<','<<m.success<<','<<m.rejected<<','<<m.errors<<','<<m.timeouts<<','<<pct(m.success)<<','<<pct(m.rejected)<<','<<pct(m.errors)<<','<<pct(m.timeouts)<<','<<m.success/elapsed<<','<<mean(m.latencies)<<','<<q(.5)<<','<<q(.95)<<','<<q(.99)<<','<<m.attempts<<','<<m.retries<<','<<(m.total?double(m.retries)/m.total:0)<<','<<m.late_responses<<','<<m.late_requests<<','<<m.duplicate_responses<<','<<m.busy_responses<<','<<m.failed_sends<<','<<m.discarded_work<<','<<m.routing_errors<<','<<m.no_candidate<<','<<m.assignments<<','<<m.session_reassignments<<','<<m.session_violations<<','<<m.failures<<','<<m.detected<<','<<m.failures-m.detected<<','<<mean(m.detection)<<','<<m.false_exclusions<<','<<m.probes<<','<<m.reports<<','<<m.peak_queue<<','<<m.queue_area/elapsed<<','<<m.system_area/elapsed<<','<<m.busy_area/(elapsed*servers.size())<<'\n';
        if(!summary)throw std::runtime_error("Write failed");
        std::ofstream server_stats(out/"servers.csv");
        server_stats<<"server_id,pool,base_rate,weight,doic_supported,received_all,completed_all,discarded_all,busy_replies_all,mean_utilization,mean_queue,peak_queue\n";
        for(size_t i=0;i<servers.size();++i) {
            const auto& s=servers[i];
            server_stats<<std::setprecision(12)<<i<<','<<s.pool<<','<<s.rate<<','<<s.weight<<','<<s.supports<<','<<s.received<<','<<s.completed<<','<<s.discarded<<','<<s.busy_replies<<','<<s.measure_busy_area/elapsed<<','<<s.measure_queue_area/elapsed<<','<<s.peak_queue<<'\n';
        }
        if(!server_stats)throw std::runtime_error("Cannot write servers.csv");
        if(c.request_trace) {
            std::ofstream raw(out/"requests.csv");
            raw<<"request_id,arrival_us,deadline_us,session_id,pool,application_id,realm_id,destination_host,retry_safe,migratable,invalid,service_work,measured,outcome,finished_us,attempts,first_server,first_sent_us,second_server,second_sent_us\n";
            const char* names[]={"open","success","rejected","error","timeout"};
            for(size_t i=0;i<requests.size();++i) {
                const auto& r=requests[i];const auto& t=tx[i];
                raw<<i<<','<<r.arrival<<',';
                if(c.deadline_ms>0)raw<<r.deadline;
                raw<<','<<r.session<<','<<r.pool<<','<<r.application_id<<','<<r.realm_id<<','<<r.host<<','<<r.retry_safe<<','<<r.migratable<<','<<r.invalid<<','<<std::setprecision(17)<<r.work<<','<<measured(i)<<','<<names[int(t.outcome)]<<','<<t.finished_at<<','<<t.count<<','<<t.attempts[0].server<<','<<t.attempts[0].sent_at<<','<<t.attempts[1].server<<','<<t.attempts[1].sent_at<<'\n';
            }
            if(!raw)throw std::runtime_error("Cannot write requests.csv");
        }
        return m;
    }
}
