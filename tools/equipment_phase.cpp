#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc,char** argv) {
  if(argc<3)return 2;
  try{
    const std::filesystem::path p=argv[1];
    std::string phase="BASE", handoff="-";
    int version=1;
    std::ifstream reader(p);
    if(reader&&!(reader>>phase>>version>>handoff))return 3;
    reader.close();
    const std::string op=argv[2];
    auto print=[&](){std::cout<<"配置 "<<phase<<" 阶段 "<<version<<" 接受请求 "<<handoff<<'\n';};
    if(op=="read"&&argc==3){print();return 0;}
    if(op!="change"||argc!=8)return 2;
    const std::string desired=argv[3],handoff_id=argv[4],physical=argv[7];
    if(handoff==handoff_id){
      if(phase!=desired)return 8;
      print();return 0;
    }
    if(std::stoi(argv[5])!=version)return 9;
    if(std::stoi(argv[6])!=version+1)return 9;
    const bool supported = (phase=="BASE" && (desired=="C01" || desired=="T14" || desired=="D14"))
        || (phase=="T14" && (desired=="T16" || desired=="C14"))
        || (phase=="C01" && desired=="T16")
        || (phase=="D14" && (desired=="D1" || desired=="D4" || desired=="F4"))
        || (phase=="F4" && desired=="D4")
        || ((phase=="T16" || phase=="C14" || phase=="D1" || phase=="D4") && desired=="C16");
    if(!supported)return 8;
    if(physical=="stayed")return 75;
    if(physical!="moved"&&physical!="moved-no-reply")return 2;
    auto temp=p;temp+=".tmp";
    {
        std::ofstream writer(temp);
        if(!(writer<<desired<<' '<<version+1<<' '<<handoff_id<<'\n'))return 3;
    }
    std::filesystem::rename(temp,p);
    if(physical=="moved-no-reply")return 75;
    phase=desired;version+=1;handoff=handoff_id;
    print();
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
