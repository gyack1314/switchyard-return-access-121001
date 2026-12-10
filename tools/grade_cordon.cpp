#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc,char** argv) {
  if(argc<3)return 2;
  try{
    const std::filesystem::path p=argv[1];
    std::string phase="covering", handoff="-", actual_surface="covering";
    int version=7;
    std::ifstream reader(p);
    if(reader&&!(reader>>phase>>version>>handoff>>actual_surface))return 3;
    reader.close();
    const std::string op=argv[2];
    auto print=[&](){std::cout<<"配置 "<<phase<<" 阶段 "<<version<<" 接受请求 "<<handoff<<" 实际地层 "<<actual_surface<<'\n';};
    if(op=="read"&&argc==3){print();return 0;}
    if(op!="change"||argc!=8)return 2;
    const std::string desired=argv[3],handoff_id=argv[4],physical=argv[7];
    if(handoff==handoff_id){
      if(phase!=desired)return 8;
      print();return 0;
    }
    if(std::stoi(argv[5])!=version)return 9;
    if(std::stoi(argv[6])!=version+1)return 9;
    const bool supported=(phase=="covering" && desired=="rolled") ||
        ((phase=="covering" || phase=="rolled") && desired=="survey-accepted");
    if(!supported)return 8;
    if(physical=="stayed")return 75;
    if(physical!="moved"&&physical!="moved-no-reply")return 2;
    if (desired=="rolled") actual_surface="rolled";
    auto temp=p;temp+=".tmp";
    {
        std::ofstream writer(temp);
        if(!(writer<<desired<<' '<<version+1<<' '<<handoff_id<<' '<<actual_surface<<'\n'))return 3;
    }
    std::filesystem::rename(temp,p);
    if(physical=="moved-no-reply")return 75;
    phase=desired;version+=1;handoff=handoff_id;
    print();
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
