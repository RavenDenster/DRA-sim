#include "sim.hpp"
#include <iostream>
#include <stdexcept>
using namespace dra;
void check(bool b,const char* m) {
    if(!b)throw std::runtime_error(m);
}
int main() {
    try {
        Config c;
        c.algorithm="wrr";
        Balancer w(c, {
            1,2,3
        });
        std::vector<Candidate> cs {
            {
                0,1,0,0
            }, {
                1,2,0,0
            }, {
                2,3,0,0
            }
        };
        std::array<int,3> count {
        };
        for(int i=0;i<60;++i)++count[w.choose(i,cs,0,3)];
        check(count==std::array<int,3> {
            10,20,30
        },"WRR weights");
        c.algorithm="lor";
        Balancer l(c, {
            1,2,3
        });
        cs[0].outstanding=9;
        cs[1].outstanding=4;
        cs[2].outstanding=7;
        check(l.choose(1,cs,0,3)==1,"LOR");
        c.algorithm="p2c";
        Balancer p(c, {
            1,2
        });
        check(p.choose(1, {
            {
                0,1,9,0
            }, {
                1,1,2,0
            }
        },0,2)==1,"P2C");
        c.algorithm="ch";
        Balancer h(c, {
            1,1,1
        });
        int old=h.choose(42,cs,0,3);
        check(h.choose(42,cs,0,3)==old,"CH stable");
        auto reduced=cs;
        reduced.erase(reduced.begin()+((old+1)%3));
        check(h.choose(42,reduced,0,2)==old,"CH unaffected key");
        c.algorithm="bounded";
        Balancer b(c, {
            1,1
        });
        check(b.choose(1, {
            {
                0,1,0,10
            }, {
                1,1,0,0
            }
        },10,2)==1,"Bounded capacity");
        check(b.choose(1, {
            {
                0,1,0,10
            }
        },10,2)==none,"Bounded no candidate");
        Bucket bucket;
        bucket.reset(0,10,2);
        check(bucket.take(0)&&bucket.take(0)&&!bucket.take(0)&&bucket.take(100000),"Token bucket");
        std::priority_queue<Event,std::vector<Event>,EventLater> q;
        q.push( {
            5,EventKind::Deadline,0
        });
        q.push( {
            5,EventKind::Response,1
        });
        q.push( {
            3,EventKind::Arrival,2
        });
        check(q.top().t==3,"Time priority");
        q.pop();
        check(q.top().kind==EventKind::Response,"Tie priority");
        check(percentile( {
            1,2,3,4
        },.95)==4,"Percentile");
        std::cout<<"Unit checks passed\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
