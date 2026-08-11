# TrackingApp
Bu projeyi oluşturmamdaki amaç, JetsonApp projesi üzerinde hazırlamış olduğum CUDA kernelleri DeepStream için optimize edip kullanabilir miyiz sorusunun cevabını aramak. Ayrıca Deepstream ile farklı modelleri daha rahat kullanmanın önünü açacak bir uygulama geliştirerek farklı projeler için esnek bir uygulama hazırlayarak optimizasyonu korunmuş bir takip sistemi oluşturmak da bir sonraki hedefim olacak.

## Çalışma Mantığı

![GStreamer based Linkage System](/assets/linkage.png)

Görmüş olduğunuz resimde Deepstream'ın çalışma mantığı kabaca gözüküyor. Derlenmiş farklı araçların birbirine GStreamer aracılığıyla bağlanmasının avantajları aşağıdaki gibidir:
- Modüler Yapı: Pipeline için oluşabilecek bütün durumları yönetmeyi daha kolay hale getirerek gerekli güncellemelerin daha kolay yapılabilmesinin önünü açar.
- Bellek Yönetimi: Normalde farklı araçlar için bellekten belleğe veri taşımaktansa belleğe veri alındıktan sonra bütün programlar aradığı veriyi aynı yerde bulacaktır. 
- Sistem Entegrasyonu: Farklı sistemlerin pipeline'a optimizasyonu çok daha rahat gerçekleştirilecektir bu sayede proje daha esnek bir yapı kazanacaktır.
- Çoklu Yayın Desteği: `nvstreammux` aracılığıyla birçok ortam verisi beraber işleme alınabilir bu sayede takip algoritmasının doğruluk değeri daha da yükselecektir.

## Planlanan Geliştirmeler

- [ ] Farklı NVIDIA Yapay Zeka Kartları için destek
- [ ] Çoklu yayın desteği
- [ ] Ayarlamaların yapılabileceği GUI & CLI arayüz
- [ ] Farklı Modeller için otomatik ayarlama desteği
- [ ] ROS2 Entegrasyonu
- [ ] Quantization seçenekleri
- [ ] Sensör verileri desteği
