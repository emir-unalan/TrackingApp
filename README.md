# TrackingApp
Bu projeyi oluşturmamdaki amaç, JetsonApp projesi üzerinde hazırlamış olduğum CUDA kernelleri DeepStream için optimize edip kullanmayı denemek. Ayrıca Deepstream ile farklı modelleri daha rahat kullanmanın önünü açacak bir uygulama geliştirerek farklı projeler için esnek bir uygulama hazırlayarak optimize bir obje takibi pipeline'ı kurmak için kolları sıvadım. Bu dosyada özellikle projenin çalışma mantığından bahsederek sistemi daha anlaşılır kılmayı amaçladım.

## Çalışma Mantığı
  
### 1. GStreamer
#### 1.1 GStreamer Nedir?

GStreamer, özellikle multimedya ögelerinin (video, ses, canlı yayın vs.) modüler bir şekilde işlenmesini sağlayan açık kaynaklı bir framework'tür. Bu framework özellikle çoklu ortam ve codec desteği ile medya oynatıcılar, yayın-aktarım sistemleri ve yapay zeka-görüntü işleme projelerinde tercih edilmektir. NVIDIA kendi hazırlamış olduğu örneklerde de DeepStream kütüphanesini bu framework üzerinde çalışacak bir biçimde kodlamıştır. Bu nedenle takip algoritmalarımı GStreamer'ın anlayabileceği bir biçimde kodlayacağım.

#### 1.2 GStreamer Çalışma Mantığı

GStreamer'a başlamadan önce bazı temel ögeler şunlardır:

- **Pipeline**: Pipeline belirli araçların birbirine farklı bağlantıları aracılığıyla oluşturulur. İçerisine gerekli araçların tanımı ve bağlantıları yapılarak farklı durumlar için farklı pipeline'lar oluşturulabilir. Bu proje içerisinde de kamera ve file-base görüntü sistemleri için ayrı ayrı pipeline'lar oluşturacağım.
- **Element**: GStreamer üzerinde çalışan her bir aracı tanımlamak için kullanılır. Graf teorisinden tanımış olduğumuz 'Node' kavramına benzer ancak giriş ve çıkış için bu kavrama göre daha detaylı bir sisteme sahiptir.
- **Pad**: Her bir elementin parametre olarak aldığı veya çıktı olarak dönderdiği değerler mevcuttur. Bu giriş/çıkış bağlantı işlemleri için bağlantı noktalarına "pad" denir.
- **Sink/Source**: Yukarıda bahsetmiş olduğum pad kavramının iki çeşididir. Bir elemente eğer veri girişi yapılan bir pad mevcutsa bu pad "sink" olarak, eğer veri çıkışı yapılan bir pad mevcutsa bu pad "source" olarak adlandırılır. 

Bahsetmiş olduğum bütün ögelerin beraber bulunduğu bir pipeline ele alalım:

<div align="center"><img width="792" height="293" alt="image" src="https://github.com/user-attachments/assets/11353053-ef47-41ce-ada4-0a32838b6b33" /></div>

Görmüş olduğunuz pipeline; video ve ses ögelerini farklı codec algoritmaları ile inceleyerek kullanıcıya sunuyor. Bu işlem sırasında 3 farklı element tipi görmekteyiz;
- Source Element: Verinin işlenmeye başlamadan önce verinin alınacağı noktanın hazırlanması üzerine kurulu bir elementtir. Üzerinde sadece source pad bulunur.
- Filter: Verinin işlenerek bir ögenin farklı bir ögeye (H264 codec video --> H262 codec video) dönüştürülmesi için kullanılan elementtir. Üzerinde source/sink padi beraber bulundurabilir hatta birden fazla source/birden fazla sink pad bulundurabilir.
- Sink Element: Veri işlendikten sonra çıktı üretmeye yönelik son işlemin gerçekleşeceği elementtir. Üzerinde sadece sink pad bulunur.

Ayrıca işleri kolaylaştırabilecek, birden fazla elementin kendi içerisinde bağlantısı halihazırda yapılmış gelen "Container" elementler de bulunur. (bkz. urisourcebin, decodebin...)

### 2. DeepStream

### 1. GStreamer
#### 1.1 GStreamer Nedir?

GStreamer, özellikle multimedya ögelerinin (video, ses, canlı yayın vs.) modüler bir şekilde işlenmesini sağlayan açık kaynaklı bir framework'tür. Bu framework özellikle çoklu ortam ve codec desteği ile medya oynatıcılar, yayın-aktarım sistemleri ve yapay zeka-görüntü işleme projelerinde tercih edilmektir. NVIDIA kendi hazırlamış olduğu örneklerde de DeepStream kütüphanesini bu framework üzerinde çalışacak bir biçimde kodlamıştır. Bu nedenle takip algoritmalarımı GStreamer'ın anlayabileceği bir biçimde kodlayacağım.

#### 1.2 GStreamer Çalışma Mantığı

GStreamer'a başlamadan önce bazı temel ögeler şunlardır:

- **Pipeline**: Pipeline belirli araçların birbirine farklı bağlantıları aracılığıyla oluşturulur. İçerisine gerekli araçların tanımı ve bağlantıları yapılarak farklı durumlar için farklı pipeline'lar oluşturulabilir. Bu proje içerisinde de kamera ve file-base görüntü sistemleri için ayrı ayrı pipeline'lar oluşturacağım.
- **Element**: GStreamer üzerinde çalışan her bir aracı tanımlamak için kullanılır. Graf teorisinden tanımış olduğumuz 'Node' kavramına benzer ancak giriş ve çıkış için bu kavrama göre daha detaylı bir sisteme sahiptir.
- **Pad**: Her bir elementin parametre olarak aldığı veya çıktı olarak dönderdiği değerler mevcuttur. Bu giriş/çıkış bağlantı işlemleri için bağlantı noktalarına "pad" denir.
- **Sink/Source**: Yukarıda bahsetmiş olduğum pad kavramının iki çeşididir. Bir elemente eğer veri girişi yapılan bir pad mevcutsa bu pad "sink" olarak, eğer veri çıkışı yapılan bir pad mevcutsa bu pad "source" olarak adlandırılır.

Bahsetmiş olduğum bütün ögelerin beraber bulunduğu bir pipeline ele alalım:

<div align="center"><img width="792" height="293" alt="image" src="https://github.com/user-attachments/assets/11353053-ef47-41ce-ada4-0a32838b6b33" /></div>

Görmüş olduğunuz pipeline; video ve ses ögelerini farklı codec algoritmaları ile inceleyerek kullanıcıya sunuyor. Bu işlem sırasında 3 farklı element tipi görmekteyiz;
- Source Element: Verinin işlenmeye başlamadan önce verinin alınacağı noktanın hazırlanması üzerine kurulu bir elementtir. Üzerinde sadece source pad bulunur.
- Filter: Verinin işlenerek bir ögenin farklı bir ögeye (H264 codec video --> H262 codec video) dönüştürülmesi için kullanılan elementtir. Üzerinde source/sink padi beraber bulundurabilir hatta birden fazla source/birden fazla sink pad bulundurabilir.
- Sink Element: Veri işlendikten sonra çıktı üretmeye yönelik son işlemin gerçekleşeceği elementtir. Üzerinde sadece sink pad bulunur.

Ayrıca işleri kolaylaştırabilecek, birden fazla elementin kendi içerisinde bağlantısı halihazırda yapılmış gelen "Container" elementler de bulunur. (bkz. urisourcebin, decodebin...)

### 2. DeepStream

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